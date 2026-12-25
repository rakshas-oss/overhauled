# NPU sparse Lanczos execution boundary

> **Plain-language guide:** An NPU is a specialized processor. Lanczos is a mathematical algorithm, SpMV is sparse matrix-vector multiplication, and FP64 means 64-bit floating point. See the [glossary of abbreviations and terms](GLOSSARY.md).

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

## Ethos-U85 status

The opt-in Linux Ethos-U85 DRM executor provides the low-level signed-int8 YU85BND1 command-stream execution path. The separate `EthosU85SparseSpmvExecutor` adapter implements the shared `NpuSpmvExecutor` contract for a matrix-specialized CSR SpMV graph. It is not a generic FP64 CSR engine: each matrix requires a Vela-compiled graph, explicit tensor quantization metadata and a matching sidecar. No implicit conversion of arbitrary CSR matrices or silent quantization is permitted.

The opt-in Linux Ethos-U85 adapter is now implemented in `ethosu_u85_sparse_spmv_executor.h/.cpp`. It executes a Vela-compiled, matrix-specialized `YU85BND1` graph through the existing DRM executor and requires a `Y85CSR1` sidecar binding the exact CSR matrix and bundle. The sidecar records a target-board calibration error and input magnitude envelope; runtime rejects matrix/bundle mismatch, tighter caller tolerances, out-of-envelope values, int8 input saturation, and insufficient workspace. See `docs/ETHOSU_U85_BUNDLE.md` for the binary contract and manifest-generation tool.

The adapter does not generate or compile the Vela graph: the graph must already implement the exact CSR SpMV operation. CPU-side conformance tests cover manifest binding and bounded rejection paths without hardware. The DRM-enabled Linux build and software-side conformance tests validate the adapter boundary, not physical U85 execution. Physical U85 execution, Vela graph correctness, calibration quality and performance remain to be validated on a target board. The complete NPU-backed Lanczos solver is implemented in `sparse_lanczos_npu_solver.h/.cpp` and proposed in [PR #154](https://github.com/rakshas-oss/overhauled/pull/154).

## Qualcomm QNN HTP adapter

The optional Windows ARM64 adapter is implemented in
`qnn_sparse_spmv_executor.h/.cpp`. It uses ONNX Runtime's QNN Execution
Provider with the HTP/NPU device selected explicitly and CPU EP fallback
disabled. It is compiled only with `ENABLE_QNN=ON`; the default build remains
vendor-free.

A matrix-specialized ONNX graph is generated offline by
`tools/generate_qnn_sparse_spmv.py`. The graph stores each CSR row in a
padded `[rows, max_row_nnz]` representation and evaluates Gather, Multiply,
and ReduceSum. This avoids dense `rows × columns` storage, but padding cost is
`rows × max_row_nnz`; generation rejects graphs above the configured
`--max-padded-elements` cap (default 8 million). It is therefore intended for
sparse matrices with bounded row-length skew, not arbitrary pathological CSR.

QNN HTP requires a quantized QDQ model. The generator preprocesses and
quantizes the graph using representative calibration samples, then measures
the quantized graph's relative L2 SpMV error on those same samples. Its
`YQNNCSR1` manifest binds the model to the exact CSR matrix using a stable
fingerprint, records the measured calibration error and maximum absolute
calibration input, and records the padded graph size. Runtime rejects a
different matrix, inputs outside that magnitude envelope, a tighter caller
error tolerance, or a workspace budget too small for the bounded padded graph and host tensors.
The QNN execution provider still owns its internal device allocator; the
adapter can bound the submitted graph footprint and host tensors, but cannot
impose a hard cap on opaque provider-internal allocations. Use representative
calibration data; a calibration measurement is not a mathematical worst-case
guarantee for unseen input distributions.

Install the x64 tooling first (`python -m pip install numpy onnx onnxruntime`);
then run quantization on x64 and deploy the resulting ONNX model and manifest
to Windows ARM64 with the ONNX Runtime QNN package:

```powershell
python tools/generate_qnn_sparse_spmv.py `
  --csr matrix.npz `
  --calibration calibration_inputs.npz `
  --output matrix.qdq.onnx `
  --manifest matrix.qnnspmv
```

Build with `-DENABLE_QNN=ON -DONNXRUNTIME_QNN_ROOT=<package-root>`.
Construct `QnnHtpSparseSpmvExecutor(model, manifest)` and call it through
`csr_spmv_npu` with an explicit `NpuSpmvOptions.max_relative_error`.
The runtime serializes access to its ONNX Runtime session. Cancellation is checked before and after Run; the current ONNX Runtime provider call is not preemptible mid-inference. Results are staged and checked for finite values before caller output is modified. Workspace checks include host input/output staging and the bounded padded graph/model footprint, but cannot hard-cap opaque provider-internal allocations. The adapter does not claim physical Snapdragon validation or a full NPU Lanczos solve. Final eigensolver convergence still needs an independent CPU FP64 residual check before it can be accepted.


## Full NPU-backed Lanczos solver

The solver API is `npu_lanczos_largest_eigenpair` in
`include/sparse_lanczos_npu_solver.h`. It accepts any configured
`NpuSpmvExecutor`, including the matrix-bound Ethos-U85 and QNN HTP adapters.
It is opt-in; no automatic backend selection or silent CPU fallback occurs.

The iteration uses the accelerator only for CSR SpMV. Deterministic starting
vector generation, FP64 `alpha`/`beta` reductions, the three-term recurrence,
two-pass full reorthogonalization, and the bounded projected Jacobi solve stay
on the host. The solver uses the same `LanczosOptions` and
`LanczosResult` contract as the CPU reference.

All workspaces are caller-owned. `NpuLanczosWorkspace` contains the ordinary
`LanczosWorkspace` plus a separate `spmv_staging` buffer of at least
`matrix.rows` doubles. The buffers must be mutually disjoint and disjoint
from CSR storage and the output eigenvector. The basis is subject to the
existing 32 MiB cap and 128-iteration limit; the SpMV adapter separately
enforces its configured workspace ceiling. No solver-owned allocation occurs
inside the iteration loop.

After constructing the Ritz vector, the solver performs a fresh CPU FP64
`A*v`, computes the Rayleigh quotient and exact residual norm, and only then
commits the eigenvector and result. `result.converged` is based on this exact
residual, not the NPU's quantized residual estimate or calibration error. A
valid but insufficiently converged result returns `NpuSpmvStatus::ok` with
`converged=false`, matching the CPU solver's non-convergence contract.
Cancellation, backend unavailability, malformed workspace, execution failure,
or numeric failure leave caller output and result unchanged.

Example workspace setup (the arrays must outlive the call):

```cpp
using namespace nvlink::math_fabric::sparse;
const std::size_t k = options.lanczos.max_iterations;
std::vector<double> basis(matrix.rows * k);
std::vector<double> work(matrix.rows), alpha(k), beta(k);
std::vector<double> projected(k * k), projected_vectors(k * k);
std::vector<double> spmv_staging(matrix.rows);
LanczosWorkspace lw{
    basis.data(), basis.size(), work.data(), work.size(),
    alpha.data(), alpha.size(), beta.data(), beta.size(),
    projected.data(), projected.size(),
    projected_vectors.data(), projected_vectors.size()
};
NpuLanczosWorkspace nw{lw, spmv_staging.data(), spmv_staging.size()};
LanczosResult result{};
auto status = npu_lanczos_largest_eigenpair(
    matrix, options, nw, executor, eigenvector.data(),
    eigenvector.size(), result, cancellation);
```

The caller must set an explicit nonzero `options.spmv.max_relative_error`
for lossy int8/QDQ execution; zero remains strict by default. The selected
adapter also enforces its matrix fingerprint, input magnitude envelope,
calibration record, supported tensor shape and resource limits. A calibration
measurement is empirical and does not prove a universal error bound.

This is a single-process solver, not distributed multi-node Lanczos. It does
not add crawler submission, broker hops, worker scheduling, cross-device
collectives or automatic NPU dispatch. Ethos-U85 and Snapdragon HTP physical
execution, matrix-specific graph correctness, calibration and end-to-end
performance still require target hardware.