// SPDX-License-Identifier: MIT
// Optional single-device CUDA sparse matrix/vector product.
#pragma once

#include "sparse_eigen.h"

namespace nvlink::math_fabric::sparse {

enum class CudaStatus : std::uint8_t {
    ok = 0,
    unavailable,
    invalid_argument,
    invalid_structure,
    size_mismatch,
    resource_limit,
    numeric_overflow,
    runtime_error,
    cancelled
};

constexpr std::size_t kMaxCudaSpmvTransferBytes = 512U * 1024U * 1024U;

// Reports runtime availability without initializing a persistent worker or
// changing global CUDA device state.
bool cuda_spmv_available() noexcept;

// Optional one-shot CUDA SpMV. Host CSR/input/output remain caller-owned.
// Temporary device storage is bounded by kMaxCudaSpmvTransferBytes and released
// before return. Output is unchanged on every failure. This primitive is not
// yet a GPU Lanczos solver; repeated host/device transfers must not be used as
// an eigensolver strategy.
CudaStatus csr_spmv_cuda(CsrMatrixView matrix, const double* input,
                         std::size_t input_size, double* output,
                         std::size_t output_size) noexcept;

} // namespace nvlink::math_fabric::sparse
