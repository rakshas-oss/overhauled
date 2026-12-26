// SPDX-License-Identifier: MIT
#include "sparse_eigen.h"
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
#include "overhauled_core.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace nvlink::math_fabric::sparse {
namespace {

bool byte_range(const void* pointer, std::size_t count, std::size_t element_size,
                std::uintptr_t& begin, std::uintptr_t& end) noexcept {
    if (count == 0) { begin = end = 0; return true; }
    if (pointer == nullptr || count > std::numeric_limits<std::size_t>::max() / element_size)
        return false;
    begin = reinterpret_cast<std::uintptr_t>(pointer);
    const auto bytes = count * element_size;
    if (begin > std::numeric_limits<std::uintptr_t>::max() - bytes) return false;
    end = begin + bytes;
    return true;
}

bool ranges_overlap(const void* left, std::size_t left_count, std::size_t left_size,
                    const void* right, std::size_t right_count, std::size_t right_size) noexcept {
    std::uintptr_t lb = 0, le = 0, rb = 0, re = 0;
    if (!byte_range(left, left_count, left_size, lb, le)
        || !byte_range(right, right_count, right_size, rb, re)) return true;
    return lb < re && rb < le;
}

} // namespace

Status validate_csr(CsrMatrixView matrix, bool symmetric,
                    double symmetry_tolerance) noexcept {
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    const OhCoreCsrView view{matrix.row_offsets, matrix.column_indices, matrix.values,
        matrix.rows, matrix.columns, matrix.nonzeros};
    return static_cast<Status>(overhauled_core_validate_csr_v1(view, symmetric, symmetry_tolerance));
#endif
    if (matrix.rows == 0 || matrix.columns == 0
        || matrix.rows > kMaxSparseRows || matrix.columns > kMaxSparseRows
        || matrix.nonzeros > kMaxSparseNonzeros || matrix.row_offsets == nullptr
        || (matrix.nonzeros != 0
            && (matrix.column_indices == nullptr || matrix.values == nullptr)))
        return Status::invalid_argument;
    if (symmetric && (matrix.rows != matrix.columns
        || !std::isfinite(symmetry_tolerance) || symmetry_tolerance <= 0.0
        || symmetry_tolerance >= 1.0))
        return Status::invalid_argument;
    if (matrix.row_offsets[0] != 0 || matrix.row_offsets[matrix.rows] != matrix.nonzeros)
        return Status::invalid_structure;

    for (std::size_t row = 0; row < matrix.rows; ++row) {
        const auto first = matrix.row_offsets[row];
        const auto last = matrix.row_offsets[row + 1];
        if (first > last || last > matrix.nonzeros) return Status::invalid_structure;
        std::uint32_t previous = 0;
        bool have_previous = false;
        for (std::size_t index = first; index < last; ++index) {
            const auto column = matrix.column_indices[index];
            if (column >= matrix.columns || (have_previous && column <= previous)
                || !std::isfinite(matrix.values[index]))
                return Status::invalid_structure;
            previous = column;
            have_previous = true;
        }
    }

    if (symmetric) {
        for (std::size_t row = 0; row < matrix.rows; ++row) {
            for (std::size_t index = matrix.row_offsets[row];
                 index < matrix.row_offsets[row + 1]; ++index) {
                const auto column = static_cast<std::size_t>(matrix.column_indices[index]);
                const auto begin = matrix.column_indices + matrix.row_offsets[column];
                const auto end = matrix.column_indices + matrix.row_offsets[column + 1];
                const auto found = std::lower_bound(begin, end, static_cast<std::uint32_t>(row));
                if (found == end || *found != row) return Status::invalid_structure;
                const auto transpose_index = static_cast<std::size_t>(found - matrix.column_indices);
                const double left = matrix.values[index];
                const double right = matrix.values[transpose_index];
                const double scale = std::max(1.0, std::max(std::fabs(left), std::fabs(right)));
                if (std::fabs(left - right) > symmetry_tolerance * scale)
                    return Status::invalid_structure;
            }
        }
    }
    return Status::ok;
}

Status csr_spmv(CsrMatrixView matrix, const double* input,
                std::size_t input_size, double* output,
                std::size_t output_size) noexcept {
    const auto validation = validate_csr(matrix, false);
    if (validation != Status::ok) return validation;
    if (input_size != matrix.columns || output_size != matrix.rows)
        return Status::size_mismatch;
    std::uintptr_t ignored_begin = 0, ignored_end = 0;
    if (!byte_range(input, input_size, sizeof(double), ignored_begin, ignored_end)
        || !byte_range(output, output_size, sizeof(double), ignored_begin, ignored_end))
        return Status::invalid_argument;
    if (ranges_overlap(input, input_size, sizeof(double),
                       output, output_size, sizeof(double)))
        return Status::invalid_argument;
    for (std::size_t i = 0; i < input_size; ++i)
        if (!std::isfinite(input[i])) return Status::invalid_argument;

    // Preflight all rows so numeric failure never leaves a partial output.
    for (std::size_t row = 0; row < matrix.rows; ++row) {
        long double sum = 0.0L;
        for (std::size_t index = matrix.row_offsets[row];
             index < matrix.row_offsets[row + 1]; ++index)
            sum += static_cast<long double>(matrix.values[index])
                 * static_cast<long double>(input[matrix.column_indices[index]]);
        if (!std::isfinite(static_cast<double>(sum))) return Status::numeric_overflow;
    }
    for (std::size_t row = 0; row < matrix.rows; ++row) {
        long double sum = 0.0L;
        for (std::size_t index = matrix.row_offsets[row];
             index < matrix.row_offsets[row + 1]; ++index)
            sum += static_cast<long double>(matrix.values[index])
                 * static_cast<long double>(input[matrix.column_indices[index]]);
        output[row] = static_cast<double>(sum);
    }
    return Status::ok;
}

} // namespace nvlink::math_fabric::sparse
