// SPDX-License-Identifier: MIT
// Bounded opt-in NPU sparse matrix/vector execution seam for Lanczos.
#pragma once

#include "sparse_eigen.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace nvlink::math_fabric::sparse {

enum class NpuSpmvStatus : std::uint8_t {
    ok = 0,
    unavailable,
    invalid_argument,
    invalid_structure,
    resource_limit,
    cancelled,
    execution_error,
    numeric_error,
};

// Vendor adapters must preserve the caller's output on failure, bound all
// device/workspace allocations, and report a validated numerical error bound
// for an explicit input envelope. Calibration-only measurements are empirical,
// not universal guarantees; callers must not extrapolate beyond that envelope.
// The matrix is immutable for the duration of the call. Adapters may compile
// or cache a matrix-specific graph, but must cap cache entries and bytes.
class NpuSpmvExecutor {
public:
    virtual ~NpuSpmvExecutor() = default;
    virtual bool available() const noexcept = 0;
    virtual NpuSpmvStatus execute(
        CsrMatrixView matrix, const double* input, std::size_t input_size,
        double* output, std::size_t output_size,
        double max_relative_error, std::size_t max_workspace_bytes,
        const std::atomic_bool* cancellation) noexcept = 0;
};

struct NpuSpmvOptions {
    // Strict by default: zero means no lossy quantization is acceptable.
    // Quantized hardware such as Ethos-U85 requires an explicit nonzero bound.
    double max_relative_error{0.0};
    std::size_t max_workspace_bytes{64U * 1024U * 1024U};
};

// Executes one NPU SpMV transactionally. The wrapper validates canonical CSR,
// dimensions, finite input, cancellation and workspace bounds, then stages
// output so caller memory is unchanged unless the executor succeeds.
// This is an SpMV primitive, not yet a complete NPU Lanczos iteration: host
// FP64 reductions, reorthogonalization and convergence remain authoritative.
// Reusable-scratch overload for iterative solvers. The caller supplies
// rows doubles of staging storage, disjoint from input, output and matrix
// storage. This avoids a host allocation on every Lanczos iteration.
NpuSpmvStatus csr_spmv_npu(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    double* staging, std::size_t staging_size,
    NpuSpmvExecutor& executor, const NpuSpmvOptions& options = {},
    const std::atomic_bool* cancellation = nullptr) noexcept;

NpuSpmvStatus csr_spmv_npu(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    NpuSpmvExecutor& executor, const NpuSpmvOptions& options = {},
    const std::atomic_bool* cancellation = nullptr) noexcept;

} // namespace nvlink::math_fabric::sparse
