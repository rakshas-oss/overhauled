# NPU sparse Lanczos execution boundary

The NPU eigensolver work starts with a deliberately narrow operation:
one bounded CSR sparse matrix/vector product (SpMV). Lanczos basis generation,
FP64 dot products, two-pass reorthogonalization, projected eigensolve and
convergence decisions remain on the host. The existing CPU implementation
continues to define correctness and deterministic behavior.

## Current implementation boundary

- `NpuSpmvExecutor` is the vendor adapter contract in
  `include/sparse_lanczos_npu.h`.
- `csr_spmv_npu` validates canonical CSR, dimensions, finite inputs,
  cancellation and workspace limits. It stages output and commits it only
  after successful execution, so failures do not partially overwrite caller
  memory. Iterative callers can supply a disjoint staging buffer to reuse
  scratch across Lanczos iterations without a per-SpMV host allocation.
- Quantized devices must be given an explicit maximum relative error. The
  default is zero, which rejects lossy execution unless the caller deliberately
  supplies a tolerance.
- Adapters must report unavailable rather than pretending to execute when
  hardware, a compatible graph or a supported shape is missing. Cache limits
  and device allocations are the adapter's responsibility and must honor the
  supplied workspace budget.

## Ethos-U85 first adapter

The first hardware target is the existing opt-in Linux Ethos-U85 DRM executor.
Its current YU85BND1 path is a fixed signed-int8 tensor graph, not a generic
FP64 CSR engine. A matrix-specific Vela graph/bundle and explicit input/output
quantization metadata are required. No implicit conversion of arbitrary CSR
matrices or silent quantization is permitted.

The next adapter milestone must provide a bounded matrix-to-graph/bundle
compiler path, quantization/error characterization against CPU FP64 SpMV,
shape/capacity rejection, cancellation and teardown tests, and physical U85
board validation. The current contract/test does not claim that a hardware
SpMV adapter or full NPU Lanczos solver is already implemented.

Qualcomm QNN remains a follow-on adapter target; it should use the same
contract while retaining its own supported tensor types, graph capabilities
and device-specific validation.
