#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Create a Y85CSR1 sidecar for a Vela-compiled YU85BND1 SpMV bundle.

The command stream must already implement y = A*x for the supplied MatrixMarket
CSR matrix. Calibration error and input envelope are measured on the target
board and passed explicitly; this tool never invents a hardware accuracy claim.
"""
import argparse
import math
import struct
from pathlib import Path


def load_matrix_market(path):
    with open(path, "r", encoding="ascii") as stream:
        header = stream.readline().strip().lower().split()
        if len(header) != 5 or header[:3] != ["%%matrixmarket", "matrix", "coordinate"]:
            raise ValueError("expected MatrixMarket coordinate input")
        field, symmetry = header[3], header[4]
        if field not in ("real", "integer", "pattern") or symmetry not in ("general", "symmetric"):
            raise ValueError("only real/integer/pattern general or symmetric matrices are supported")
        line = stream.readline()
        while line.startswith("%"):
            line = stream.readline()
        rows, columns, count = map(int, line.split())
        if (rows <= 0 or columns <= 0 or count <= 0 or rows > (1 << 20) or
                columns > (1 << 20) or count > (1 << 26)):
            raise ValueError("matrix dimensions/nonzeros are outside supported sparse limits")
        entries = [[] for _ in range(rows)]
        observed = 0
        for line in stream:
            line = line.strip()
            if not line or line.startswith("%"):
                continue
            parts = line.split()
            r, c = int(parts[0]) - 1, int(parts[1]) - 1
            value = 1.0 if field == "pattern" else float(parts[2])
            if not (0 <= r < rows and 0 <= c < columns) or not math.isfinite(value):
                raise ValueError("invalid coordinate or non-finite matrix value")
            entries[r].append((c, value))
            if symmetry == "symmetric" and r != c:
                if rows != columns:
                    raise ValueError("symmetric matrix must be square")
                entries[c].append((r, value))
            observed += 1
        if observed != count:
            raise ValueError("declared MatrixMarket nonzero count does not match data")
    offsets = [0]
    indices, values = [], []
    for row in entries:
        row.sort(key=lambda item: item[0])
        previous = -1
        for col, value in row:
            if col == previous:
                raise ValueError("duplicate CSR coordinate; canonicalize the MatrixMarket input first")
            previous = col
            indices.append(col)
            values.append(value)
        offsets.append(len(indices))
    return rows, columns, offsets, indices, values


def fingerprint(rows, columns, offsets, indices, values):
    h = 14695981039346656037
    def add(data):
        nonlocal h
        for byte in data:
            h ^= byte
            h = (h * 1099511628211) & 0xffffffffffffffff
    add(struct.pack("<QQQ", rows, columns, len(indices)))
    for value in offsets:
        add(struct.pack("<Q", value))
    for value in indices:
        add(struct.pack("<I", value))
    for value in values:
        add(struct.pack("<d", value))
    return h


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--matrix", required=True, help="canonical MatrixMarket coordinate matrix")
    parser.add_argument("--bundle", required=True, help="Vela-generated YU85BND1 SpMV bundle")
    parser.add_argument("--output", required=True, help="write Y85CSR1 sidecar here")
    parser.add_argument("--max-abs-input", type=float, required=True,
                        help="maximum absolute input observed in target-board calibration")
    parser.add_argument("--calibration-max-relative-error", type=float, required=True,
                        help="measured relative L2 error versus CPU FP64 reference")
    args = parser.parse_args()

    rows, columns, offsets, indices, values = load_matrix_market(args.matrix)
    if rows > 1 << 20 or columns > 1 << 20 or len(indices) > 1 << 26:
        raise ValueError("matrix exceeds Overhauled sparse matrix limits")
    if not math.isfinite(args.max_abs_input) or args.max_abs_input <= 0:
        raise ValueError("--max-abs-input must be finite and positive")
    if (not math.isfinite(args.calibration_max_relative_error) or
            args.calibration_max_relative_error < 0 or
            args.calibration_max_relative_error >= 1):
        raise ValueError("calibration error must be finite and in [0, 1)")

    bundle = Path(args.bundle).read_bytes()
    if len(bundle) < 64 or bundle[:8] != b"YU85BND1":
        raise ValueError("invalid or truncated YU85BND1 bundle")
    fields = struct.unpack_from("<10I", bundle, 8)
    version, _sram, _cmd_size, _regions, _in_region, _out_region, _in_off, _out_off, in_count, out_count = fields
    if version != 1 or in_count != columns or out_count != rows:
        raise ValueError("Vela bundle input/output tensor shape does not match CSR matrix")

    bundle_hash = 14695981039346656037
    for byte in bundle:
        bundle_hash ^= byte
        bundle_hash = (bundle_hash * 1099511628211) & 0xffffffffffffffff
    sidecar = (b"Y85CSR1\0" + struct.pack("<IIIIQQdd", 1, rows, columns, len(indices),
              fingerprint(rows, columns, offsets, indices, values), bundle_hash,
              args.max_abs_input, args.calibration_max_relative_error))
    Path(args.output).write_bytes(sidecar)
    print(f"wrote {args.output}: {rows}x{columns}, nnz={len(indices)}, "
          f"fingerprint={fingerprint(rows, columns, offsets, indices, values):016x}")


if __name__ == "__main__":
    main()
