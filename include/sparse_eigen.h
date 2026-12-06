// SPDX-License-Identifier: MIT
// Bounded CPU reference primitives for sparse symmetric eigensolver work.
#pragma once

#include <cstddef>
#include <cstdint>

namespace nvlink::math_fabric::sparse {

enum class Status : std::uint8_t {
    ok = 0,
    invalid_argument,
    invalid_structure,
    size_mismatch,
    numeric_overflow
};

// Non-owning canonical CSR view. Each row's column indices must be strictly
// increasing; row_offsets has rows + 1 entries. The caller owns all storage.
struct CsrMatrixView {
    const std::size_t* row_offsets{nullptr};
    const std::uint32_t* column_indices{nullptr};
    const double* values{nullptr};
    std::size_t rows{0};
    std::size_t columns{0};
    std::size_t nonzeros{0};
};

constexpr std::size_t kMaxSparseRows = 1U << 20;
constexpr std::size_t kMaxSparseNonzeros = 1U << 26;

// Validates CSR bounds, monotonic offsets, finite values, in-range columns,
// and strictly increasing columns within each row. If symmetric is requested,
// the matrix must be square and symmetric within the supplied relative tolerance.
Status validate_csr(CsrMatrixView matrix, bool symmetric = false,
                    double symmetry_tolerance = 1.0e-12) noexcept;

// Allocation-free CPU reference SpMV. The complete result is checked for
// overflow before output is modified. Input/output overlap is rejected.
Status csr_spmv(CsrMatrixView matrix, const double* input,
                std::size_t input_size, double* output,
                std::size_t output_size) noexcept;

} // namespace nvlink::math_fabric::sparse
