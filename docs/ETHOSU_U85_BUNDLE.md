# Ethos-U85 model bundle (YU85BND1)

> **Plain-language guide:** Ethos-U85 is an Arm accelerator product. DRM here is Linux Direct Rendering Manager, and bundle labels identify prepared files, not physical hardware validation. See the [glossary of abbreviations and terms](GLOSSARY.md).

The mainline Linux DRM executor consumes a Vela-compiled command stream and
its preallocated memory regions. It does **not** translate arbitrary doubles
into an NPU graph. The broker's existing vector interface is an adapter for a
single signed-int8 input tensor and a single signed-int8 output tensor.

All integers and IEEE-754 float32 values are little-endian. The file layout is:

| Field | Type | Meaning |
|---|---:|---|
| Magic | 8 bytes | ASCII `YU85BND1` |
| Version | u32 | 1 |
| SRAM size | u32 | bytes requested for the job |
| Command-stream size | u32 | Vela command-stream bytes |
| Region count | u32 | 1..8 |
| Input region | u32 | region index containing input tensor |
| Output region | u32 | region index containing output tensor |
| Input offset | u32 | byte offset in input region |
| Output offset | u32 | byte offset in output region |
| Input elements | u32 | signed-int8 input count |
| Output elements | u32 | signed-int8 output count |
| Input scale | f32 | positive quantization scale |
| Input zero point | i32 | signed-int8 zero point |
| Output scale | f32 | positive dequantization scale |
| Output zero point | i32 | signed-int8 zero point |
| Command stream | bytes | Vela-generated U85 command stream |
| Regions | repeated | u32 byte length followed by region bytes |

The input and output tensor ranges must fit inside their selected regions.
The bundle must contain the Vela memory-region layout expected by its command
stream. The runtime copies each region into a DRM buffer object, patches the
input tensor, submits one job with the command BO and up to eight region BOs,
waits on the output BO, and dequantizes the output.

The executor uses the mainline `DRM_IOCTL_ETHOSU_*` ABI in
`include/uapi/drm/ethosu_accel.h`. It discovers writable render nodes
`/dev/dri/renderD128..` and can be pinned with `ETHOSU_DRM_DEVICE` or the
`--ethosu-device` option. It is opt-in: use `--npu-ethosu-bundle path`.
The simulated executor remains available only through `--npu-simulated`.

This implementation requires a kernel exposing the mainline Ethos-U DRM UAPI
and a command stream compiled for the attached U85. The broker CI can compile
and test the bundle parser without physical hardware; successful compilation
is not evidence of a board-level inference run.


## Matrix-specialized CSR SpMV bundle

The sparse Lanczos adapter is a separate, opt-in Math Fabric path. It reuses
the DRM executor but requires a Vela command stream whose input tensor is the
dense Krylov vector (length = CSR columns) and whose output tensor is the
SpMV result (length = CSR rows). The command stream must implement the exact
matrix operation \(y=Ax\); the runtime does not upload CSR values or build a
graph dynamically. The matrix is compiled into the Vela graph.

A sidecar file binds the bundle to one canonical CSR matrix:

| Field | Encoding | Meaning |
|---|---:|---|
| Magic | 8 bytes | `Y85CSR1\0` |
| Version | u32 | 1 |
| Rows, columns, nonzeros | 3 × u32 | Exact CSR shape |
| Matrix fingerprint | u64 | FNV-1a over dimensions, row offsets, indices and IEEE-754 values |
| Bundle fingerprint | u64 | FNV-1a over the complete `YU85BND1` file |
| Maximum absolute input | f64 | Calibration input envelope |
| Calibration relative error | f64 | Measured relative L2 error versus CPU FP64 |

First package the Vela command stream and its memory-region images. Supply the
region files in the order expected by the command stream and use the tensor
metadata emitted by the Vela build:

```sh
python3 tools/package_ethosu_u85_bundle.py \
  --command-stream u85_spmv.cmd \
  --region input_region.bin --region output_region.bin \
  --output matrix.yu85bnd --sram-size 262144 \
  --input-region 0 --output-region 1 \
  --input-elements 4096 --output-elements 4096 \
  --input-scale 0.0078125 --input-zero-point 0 \
  --output-scale 0.015625 --output-zero-point 0
```

Generate the sidecar only after a matching Vela bundle has been built and
measured on the target board:

```sh
python3 tools/generate_ethosu_sparse_spmv_manifest.py \
  --matrix matrix.mtx \
  --bundle matrix.yu85bnd \
  --output matrix.y85csr \
  --max-abs-input 1.0 \
  --calibration-max-relative-error 0.002
```

The error and input-envelope arguments are measurements supplied by the
operator; the packer does not compile a TFLite/Vela graph and the sidecar tool
does not perform hardware calibration. The FNV-1a fingerprints detect ordinary
matrix/bundle mismatches; they are not cryptographic authenticity checks. The sidecar is bound to the exact bundle bytes and exact
canonical CSR values. Runtime rejects a different matrix or bundle, a caller
tolerance tighter than the recorded calibration result, inputs outside the
calibration envelope, int8 input saturation, and insufficient host/device
workspace budget.

The adapter serializes access to its DRM executor and reuses the host input
buffer. The DRM backend currently checks cancellation before submission and
after completion; an in-flight kernel is not preemptible through this API.
Workspace accounting conservatively includes host scratch and two copies of
the command/region footprint (host bundle plus DRM mappings). Opaque kernel
driver allocations remain outside userspace's hard control. This is an
SpMV backend only: Lanczos reductions, reorthogonalization and convergence
remain FP64 on the host, and final residual validation remains mandatory.
