#!/usr/bin/env python3
"""Generate a fixed-shape QNN HTP CSR-SpMV ONNX graph and validation manifest.

Input NPZ keys: row_offsets (int64), column_indices (uint32/int32),
values (float64), rows (scalar), columns (scalar).
Calibration NPZ key: x with shape [samples, columns], float32/float64.
Run this tool on x64 with ONNX Runtime's QNN quantization utilities installed.
"""
from __future__ import annotations

import argparse
import math
import struct
from pathlib import Path

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper


def fingerprint(rows: int, columns: int, offsets: np.ndarray,
                indices: np.ndarray, values: np.ndarray) -> str:
    h = 14695981039346656037
    def feed(data: bytes) -> None:
        nonlocal h
        for b in data:
            h ^= b
            h = (h * 1099511628211) & 0xffffffffffffffff
    feed(struct.pack("<QQQ", rows, columns, len(indices)))
    for v in offsets:
        feed(struct.pack("<Q", int(v)))
    for v in indices:
        feed(struct.pack("<I", int(v)))
    for v in values:
        feed(struct.pack("<d", float(v)))
    return f"{h:016x}"


def load_csr(path: Path):
    with np.load(path, allow_pickle=False) as data:
        offsets_raw = np.asarray(data["row_offsets"])
        indices_raw = np.asarray(data["column_indices"])
        values = np.asarray(data["values"], dtype=np.float64)
        rows = int(np.asarray(data["rows"]).item())
        columns = int(np.asarray(data["columns"]).item())
    if rows <= 0 or rows > (1 << 20) or columns <= 0 or columns > (1 << 32):
        raise ValueError("CSR dimensions exceed Math Fabric limits")
    if not np.issubdtype(offsets_raw.dtype, np.integer):
        raise ValueError("CSR row offsets must be integers")
    if not np.issubdtype(indices_raw.dtype, np.integer):
        raise ValueError("CSR column indices must be integers")
    if offsets_raw.shape != (rows + 1,):
        raise ValueError("invalid CSR row-offset shape")
    if indices_raw.ndim != 1 or values.shape != indices_raw.shape:
        raise ValueError("CSR index/value arrays must be equal-length vectors")
    if len(indices_raw) > (1 << 26):
        raise ValueError("CSR nonzero count exceeds Math Fabric limit")
    if np.any(offsets_raw < 0) or np.any(offsets_raw > len(indices_raw)):
        raise ValueError("CSR row offsets exceed nonzero range")
    if np.any(indices_raw < 0) or np.any(indices_raw >= columns):
        raise ValueError("CSR column indices are outside matrix dimensions")
    offsets = offsets_raw.astype(np.int32)
    indices = indices_raw.astype(np.uint32)
    if offsets[0] != 0 or offsets[-1] != len(indices):
        raise ValueError("invalid CSR endpoint offsets")
    if np.any(offsets[1:] < offsets[:-1]) or np.any(offsets < 0):
        raise ValueError("CSR row offsets must be monotonic")
    if (np.any(indices >= columns) or not np.all(np.isfinite(values))
            or np.any(np.abs(values) > np.finfo(np.float32).max)):
        raise ValueError("CSR columns or values are invalid for the float32 QNN graph")
    max_row = 0
    for row in range(rows):
        lo, hi = int(offsets[row]), int(offsets[row + 1])
        if np.any(indices[lo + 1:hi] <= indices[lo:hi - 1]):
            raise ValueError("CSR columns must be strictly increasing per row")
        max_row = max(max_row, hi - lo)
    if max_row == 0:
        raise ValueError("an all-zero matrix has no executable CSR-SpMV graph")
    return rows, columns, offsets, indices, values, max_row


def make_model(path: Path, rows: int, columns: int, offsets: np.ndarray,
               indices: np.ndarray, values: np.ndarray, max_row: int) -> int:
    padded_indices = np.zeros((rows, max_row), dtype=np.int32)
    padded_values = np.zeros((rows, max_row), dtype=np.float32)
    for row in range(rows):
        lo, hi = int(offsets[row]), int(offsets[row + 1])
        count = hi - lo
        if count:
            padded_indices[row, :count] = indices[lo:hi]
            padded_values[row, :count] = values[lo:hi].astype(np.float32)
    x = helper.make_tensor_value_info("x", TensorProto.FLOAT, [columns])
    y = helper.make_tensor_value_info("y", TensorProto.FLOAT, [rows])
    nodes = [
        helper.make_node("Gather", ["x", "column_indices"], ["gathered"], axis=0),
        helper.make_node("Mul", ["gathered", "values"], ["products"]),
        helper.make_node("ReduceSum", ["products", "reduce_axes"], ["y"], keepdims=0),
    ]
    graph = helper.make_graph(
        nodes, "overhauled_qnn_csr_spmv", [x], [y],
        [numpy_helper.from_array(padded_indices, "column_indices"),
         numpy_helper.from_array(padded_values, "values"),
         numpy_helper.from_array(np.asarray([1], dtype=np.int64), "reduce_axes")])
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 13)],
                              producer_name="overhauled-qnn-spmv")
    model.ir_version = min(model.ir_version, 9)
    onnx.checker.check_model(model)
    onnx.save(model, path)
    return rows * max_row


class CalibrationReader:
    def __init__(self, samples: np.ndarray):
        self.samples = np.asarray(samples, dtype=np.float32)
        self.index = 0

    def get_next(self):
        if self.index >= len(self.samples):
            return None
        item = {"x": self.samples[self.index]}
        self.index += 1
        return item

    def rewind(self):
        self.index = 0


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--csr", type=Path, required=True)
    parser.add_argument("--calibration", type=Path, required=True,
                        help="NPZ containing representative x samples [N, columns]")
    parser.add_argument("--output", type=Path, required=True,
                        help="Output quantized QDQ ONNX model path")
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--max-padded-elements", type=int, default=8_000_000)
    args = parser.parse_args()

    if args.max_padded_elements <= 0 or args.max_padded_elements > 8_000_000:
        raise ValueError("--max-padded-elements must be in [1, 8000000]")
    rows, columns, offsets, indices, values, max_row = load_csr(args.csr)
    padded = rows * max_row
    if padded > args.max_padded_elements:
        raise ValueError(f"padded graph has {padded} elements; configured cap is "
                         f"{args.max_padded_elements}")
    with np.load(args.calibration, allow_pickle=False) as data:
        samples = np.asarray(data["x"], dtype=np.float32)
    if samples.ndim != 2 or samples.shape[1] != columns or len(samples) < 2:
        raise ValueError("calibration x must have shape [at least 2, columns]")
    if not np.all(np.isfinite(samples)):
        raise ValueError("calibration samples must be finite")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.manifest.parent.mkdir(parents=True, exist_ok=True)
    fp32_model = args.output.with_suffix(".fp32.onnx")
    padded_count = make_model(fp32_model, rows, columns, offsets, indices,
                              values, max_row)

    # QNN HTP requires a quantized QDQ graph. Quantization tooling is supported
    # on x64; the resulting model is intended for the Windows ARM64 runtime.
    from onnxruntime.quantization import QuantType, quantize
    from onnxruntime.quantization.execution_providers.qnn import (
        get_qnn_qdq_config, qnn_preprocess_model)
    import onnxruntime as ort

    preprocessed = args.output.with_suffix(".preprocessed.onnx")
    changed = qnn_preprocess_model(str(fp32_model), str(preprocessed))
    quant_input = preprocessed if changed else fp32_model
    reader = CalibrationReader(samples)
    config = get_qnn_qdq_config(quant_input, reader,
                                activation_type=QuantType.QUInt16,
                                weight_type=QuantType.QUInt8)
    quantize(quant_input, str(args.output), config)

    # Measure the quantized graph through the CPU EP over the exact calibration
    # set. This is a measured calibration envelope, not a mathematical
    # worst-case guarantee for arbitrary future inputs.
    session = ort.InferenceSession(str(args.output), providers=["CPUExecutionProvider"])
    max_error = 0.0
    max_abs_input = float(np.max(np.abs(samples)))
    if not math.isfinite(max_abs_input) or max_abs_input <= 0.0:
        raise ValueError("calibration inputs must include a nonzero finite magnitude")
    for sample in samples:
        actual = session.run(["y"], {"x": sample})[0].astype(np.float64)
        reference = np.zeros(rows, dtype=np.float64)
        for row in range(rows):
            lo, hi = int(offsets[row]), int(offsets[row + 1])
            reference[row] = np.dot(values[lo:hi], sample[indices[lo:hi]].astype(np.float64))
        denom = max(float(np.linalg.norm(reference)), np.finfo(np.float64).tiny)
        error = float(np.linalg.norm(actual.astype(np.float64) - reference) / denom)
        max_error = max(max_error, error)
    if not math.isfinite(max_error) or max_error >= 1.0:
        raise RuntimeError("quantized calibration error is outside the supported range")

    manifest = [
        "magic=YQNNCSR1",
        f"rows={rows}",
        f"columns={columns}",
        f"nonzeros={len(indices)}",
        f"padded_elements={padded_count}",
        f"fingerprint={fingerprint(rows, columns, offsets, indices, values)}",
        f"calibration_max_relative_error={max_error:.17g}",
        f"max_abs_input={max_abs_input:.17g}",
    ]
    args.manifest.write_text("\n".join(manifest) + "\n", encoding="ascii")
    fp32_model.unlink(missing_ok=True)
    preprocessed.unlink(missing_ok=True)
    print(f"wrote {args.output}; calibration max relative L2 error={max_error:.8g}")


if __name__ == "__main__":
    main()
