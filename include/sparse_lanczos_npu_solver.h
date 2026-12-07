// SPDX-License-Identifier: MIT
// Complete opt-in Lanczos solver using a bounded NPU SpMV executor.
#pragma once

#include "sparse_lanczos.h"
#include "sparse_lanczos_npu.h"

namespace nvlink::math_fabric::sparse {

struct NpuLanczosOptions {
    LanczosOptions lanczos{};
    NpuSpmvOptions spmv{};
};

// The standard Lanczos workspace is caller-owned. spmv_staging must provide
// rows doubles disjoint from every other workspace buffer and the CSR matrix.
// It is reused on every iteration, so the hot loop performs no host allocation.
struct NpuLanczosWorkspace {
    LanczosWorkspace lanczos{};
    double* spmv_staging{nullptr};
    std::size_t spmv_staging_capacity{0};
};

// Runs the full symmetric Lanczos algorithm with NPU CSR SpMV and host FP64
// recurrence, two-pass reorthogonalization and projected Jacobi solve.
// Before returning success, it recomputes A*v on the CPU in FP64 and reports
// the exact residual norm for the returned Ritz vector. This final check is
// intentionally independent of the accelerator's quantized result.
// Output vector and result are committed only after the complete solve passes
// structural/numeric checks. A valid non-converged Ritz pair returns ok with
// result.converged=false, matching the CPU solver contract.
NpuSpmvStatus npu_lanczos_largest_eigenpair(
    CsrMatrixView matrix, const NpuLanczosOptions& options,
    NpuLanczosWorkspace workspace, NpuSpmvExecutor& executor,
    double* eigenvector, std::size_t eigenvector_size,
    LanczosResult& result,
    const std::atomic_bool* cancellation = nullptr) noexcept;

} // namespace nvlink::math_fabric::sparse
