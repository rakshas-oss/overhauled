// SPDX-License-Identifier: MIT
#include "sparse_lanczos_npu.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <vector>

namespace nvlink::math_fabric::sparse {
namespace {

bool ranges_overlap(const void* a, std::size_t a_bytes,
                    const void* b, std::size_t b_bytes) noexcept {
    if (a_bytes == 0 || b_bytes == 0) return false;
    if (!a || !b) return true;
    const auto ap = reinterpret_cast<std::uintptr_t>(a);
    const auto bp = reinterpret_cast<std::uintptr_t>(b);
    if (a_bytes > std::numeric_limits<std::uintptr_t>::max() - ap
        || b_bytes > std::numeric_limits<std::uintptr_t>::max() - bp)
        return true;
    return ap < bp + b_bytes && bp < ap + a_bytes;
}

} // namespace

NpuSpmvStatus csr_spmv_npu(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    double* staging, std::size_t staging_size,
    NpuSpmvExecutor& executor, const NpuSpmvOptions& options,
    const std::atomic_bool* cancellation) noexcept {
    if (!input || !output || !staging || input_size != matrix.columns
        || output_size != matrix.rows || staging_size < matrix.rows
        || !std::isfinite(options.max_relative_error)
        || options.max_relative_error < 0.0
        || options.max_relative_error >= 1.0
        || options.max_workspace_bytes == 0)
        return NpuSpmvStatus::invalid_argument;
    if (validate_csr(matrix, false) != Status::ok)
        return NpuSpmvStatus::invalid_structure;
    if (matrix.rows > std::numeric_limits<std::size_t>::max() / sizeof(double)
        || input_size > std::numeric_limits<std::size_t>::max() / sizeof(double))
        return NpuSpmvStatus::resource_limit;
    const std::size_t output_bytes = matrix.rows * sizeof(double);
    const std::size_t input_bytes = input_size * sizeof(double);
    if (output_bytes > options.max_workspace_bytes)
        return NpuSpmvStatus::resource_limit;
    const std::size_t row_offset_bytes = (matrix.rows + 1) * sizeof(std::size_t);
    const std::size_t column_index_bytes = matrix.nonzeros * sizeof(std::uint32_t);
    const std::size_t value_bytes = matrix.nonzeros * sizeof(double);
    if (ranges_overlap(input, input_bytes, output, output_bytes)
        || ranges_overlap(input, input_bytes, staging, output_bytes)
        || ranges_overlap(output, output_bytes, staging, output_bytes)
        || ranges_overlap(output, output_bytes, matrix.row_offsets, row_offset_bytes)
        || ranges_overlap(output, output_bytes, matrix.column_indices, column_index_bytes)
        || ranges_overlap(output, output_bytes, matrix.values, value_bytes)
        || ranges_overlap(staging, output_bytes, matrix.row_offsets, row_offset_bytes)
        || ranges_overlap(staging, output_bytes, matrix.column_indices, column_index_bytes)
        || ranges_overlap(staging, output_bytes, matrix.values, value_bytes))
        return NpuSpmvStatus::invalid_argument;
    for (std::size_t i = 0; i < input_size; ++i)
        if (!std::isfinite(input[i])) return NpuSpmvStatus::numeric_error;
    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return NpuSpmvStatus::cancelled;
    if (!executor.available()) return NpuSpmvStatus::unavailable;

    const auto status = executor.execute(
        matrix, input, input_size, staging, matrix.rows,
        options.max_relative_error, options.max_workspace_bytes, cancellation);
    if (status != NpuSpmvStatus::ok) return status;
    for (std::size_t i = 0; i < matrix.rows; ++i)
        if (!std::isfinite(staging[i])) return NpuSpmvStatus::numeric_error;
    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return NpuSpmvStatus::cancelled;
    std::copy(staging, staging + matrix.rows, output);
    return NpuSpmvStatus::ok;
}

NpuSpmvStatus csr_spmv_npu(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    NpuSpmvExecutor& executor, const NpuSpmvOptions& options,
    const std::atomic_bool* cancellation) noexcept {
    if (matrix.rows > std::numeric_limits<std::size_t>::max() / sizeof(double)
        || matrix.rows * sizeof(double) > options.max_workspace_bytes)
        return NpuSpmvStatus::resource_limit;
    std::unique_ptr<double[]> staging(new (std::nothrow) double[matrix.rows]);
    if (!staging) return NpuSpmvStatus::resource_limit;
    return csr_spmv_npu(matrix, input, input_size, output, output_size,
                        staging.get(), matrix.rows, executor, options, cancellation);
}

} // namespace nvlink::math_fabric::sparse
