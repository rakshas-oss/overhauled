// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_spmv.h"

#include <cuda_runtime.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>

namespace nvlink::math_fabric::sparse {
namespace {
struct ActiveDeviceRestore {
    int previous{-1};
    bool valid{false};
    ActiveDeviceRestore() noexcept : valid(cudaGetDevice(&previous) == cudaSuccess) {}
    ~ActiveDeviceRestore() {
        if (valid) (void)cudaSetDevice(previous);
    }
};
struct DeviceBuffer {
    void* pointer{nullptr};
    ~DeviceBuffer() { if (pointer) (void)cudaFree(pointer); }
    bool allocate(std::size_t bytes) noexcept {
        return bytes == 0 || cudaMalloc(&pointer, bytes) == cudaSuccess;
    }
};
bool product(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (a && b > std::numeric_limits<std::size_t>::max() / a) return false;
    out = a * b;
    return true;
}
bool overlaps(const void* a, std::size_t as, const void* b, std::size_t bs) noexcept {
    if (!as || !bs) return false;
    const auto ap = reinterpret_cast<std::uintptr_t>(a);
    const auto bp = reinterpret_cast<std::uintptr_t>(b);
    if (!a || !b || as > std::numeric_limits<std::uintptr_t>::max() - ap
        || bs > std::numeric_limits<std::uintptr_t>::max() - bp) return true;
    return ap < bp + bs && bp < ap + as;
}
__global__ void partition_spmv(const std::size_t* offsets,
    const std::uint32_t* columns, const double* values, const double* x,
    double* y, std::size_t rows) {
    const std::size_t row = static_cast<std::size_t>(blockIdx.x) * blockDim.x
                          + threadIdx.x;
    if (row >= rows) return;
    double sum = 0.0;
    for (std::size_t j = offsets[row]; j < offsets[row + 1]; ++j)
        sum += values[j] * x[columns[j]];
    y[row] = sum;
}
} // namespace

CudaStatus csr_spmv_multi_cuda(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    const CudaLanczosDeviceTopology& topology, std::size_t max_device_bytes,
    const std::atomic_bool* cancellation) noexcept {
    if (!input || !output || input_size != matrix.columns
        || output_size != matrix.rows || max_device_bytes == 0)
        return CudaStatus::invalid_argument;
    if (validate_csr(matrix, true) != Status::ok)
        return CudaStatus::invalid_structure;
    std::size_t input_bytes = 0, output_bytes = 0, offsets_bytes = 0;
    std::size_t columns_bytes = 0, values_bytes = 0;
    if (!product(matrix.columns, sizeof(double), input_bytes)
        || !product(matrix.rows, sizeof(double), output_bytes)
        || !product(matrix.rows + 1, sizeof(std::size_t), offsets_bytes)
        || !product(matrix.nonzeros, sizeof(std::uint32_t), columns_bytes)
        || !product(matrix.nonzeros, sizeof(double), values_bytes))
        return CudaStatus::resource_limit;
    if (overlaps(input, input_bytes, output, output_bytes)
        || overlaps(output, output_bytes, matrix.row_offsets, offsets_bytes)
        || overlaps(output, output_bytes, matrix.column_indices, columns_bytes)
        || overlaps(output, output_bytes, matrix.values, values_bytes))
        return CudaStatus::invalid_argument;
    for (std::size_t i = 0; i < matrix.columns; ++i)
        if (!std::isfinite(input[i])) return CudaStatus::numeric_overflow;
    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return CudaStatus::cancelled;

    CudaLanczosRowPartition partitions[kMaxCudaLanczosDevices]{};
    std::size_t partition_count = 0;
    const auto planned = cuda_lanczos_plan_row_partitions(
        matrix, topology, max_device_bytes, partitions,
        kMaxCudaLanczosDevices, partition_count);
    if (planned != CudaStatus::ok) return planned;

    std::unique_ptr<double[]> staged(new (std::nothrow) double[matrix.rows]);
    std::unique_ptr<std::size_t[]> local_offsets(
        new (std::nothrow) std::size_t[matrix.rows + 1]);
    if (!staged || !local_offsets) return CudaStatus::resource_limit;

    ActiveDeviceRestore restore;
    if (!restore.valid) return CudaStatus::runtime_error;
    for (std::size_t p = 0; p < partition_count; ++p) {
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return CudaStatus::cancelled;
        const auto& part = partitions[p];
        if (cudaSetDevice(part.device_ordinal) != cudaSuccess)
            return CudaStatus::runtime_error;

        const std::size_t rows = part.row_count;
        const std::size_t nnz = part.nonzero_count;
        std::size_t offsets_bytes = 0, columns_bytes = 0, values_bytes = 0;
        std::size_t local_output_bytes = 0;
        if (!product(rows + 1, sizeof(std::size_t), offsets_bytes)
            || !product(nnz, sizeof(std::uint32_t), columns_bytes)
            || !product(nnz, sizeof(double), values_bytes)
            || !product(rows, sizeof(double), local_output_bytes))
            return CudaStatus::resource_limit;
        for (std::size_t i = 0; i <= rows; ++i)
            local_offsets[i] = matrix.row_offsets[part.first_row + i]
                             - part.first_nonzero;

        {
            DeviceBuffer d_offsets, d_columns, d_values, d_input, d_output;
            if (!d_offsets.allocate(offsets_bytes)
                || !d_columns.allocate(columns_bytes)
                || !d_values.allocate(values_bytes)
                || !d_input.allocate(input_bytes)
                || !d_output.allocate(local_output_bytes))
                return CudaStatus::resource_limit;
            if (cudaMemcpy(d_offsets.pointer, local_offsets.get(), offsets_bytes,
                           cudaMemcpyHostToDevice) != cudaSuccess
                || (columns_bytes && cudaMemcpy(d_columns.pointer,
                    matrix.column_indices + part.first_nonzero, columns_bytes,
                    cudaMemcpyHostToDevice) != cudaSuccess)
                || (values_bytes && cudaMemcpy(d_values.pointer,
                    matrix.values + part.first_nonzero, values_bytes,
                    cudaMemcpyHostToDevice) != cudaSuccess)
                || cudaMemcpy(d_input.pointer, input, input_bytes,
                              cudaMemcpyHostToDevice) != cudaSuccess)
                return CudaStatus::runtime_error;
            constexpr unsigned threads = 256;
            const unsigned blocks = static_cast<unsigned>((rows + threads - 1) / threads);
            partition_spmv<<<blocks, threads>>>(
                static_cast<const std::size_t*>(d_offsets.pointer),
                static_cast<const std::uint32_t*>(d_columns.pointer),
                static_cast<const double*>(d_values.pointer),
                static_cast<const double*>(d_input.pointer),
                static_cast<double*>(d_output.pointer), rows);
            if (cudaGetLastError() != cudaSuccess
                || cudaDeviceSynchronize() != cudaSuccess)
                return CudaStatus::runtime_error;
            if (cudaMemcpy(staged.get() + part.first_row, d_output.pointer,
                           local_output_bytes, cudaMemcpyDeviceToHost) != cudaSuccess)
                return CudaStatus::runtime_error;
        }
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return CudaStatus::cancelled;
    }
    // Restore the caller's active device before committing host output.
    if (cudaSetDevice(restore.previous) != cudaSuccess)
        return CudaStatus::runtime_error;
    restore.valid = false;
    for (std::size_t i = 0; i < matrix.rows; ++i)
        if (!std::isfinite(staged[i])) return CudaStatus::numeric_overflow;
    for (std::size_t i = 0; i < matrix.rows; ++i) output[i] = staged[i];
    return CudaStatus::ok;
}
} // namespace nvlink::math_fabric::sparse
