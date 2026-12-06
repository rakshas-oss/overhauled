// SPDX-License-Identifier: MIT
#include "sparse_eigen_cuda.h"

#include <cuda_runtime.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <new>

namespace nvlink::math_fabric::sparse {
namespace {

struct DeviceBuffer {
    void* pointer{nullptr};
    ~DeviceBuffer() { if (pointer != nullptr) (void)cudaFree(pointer); }
    bool allocate(std::size_t bytes) noexcept {
        return bytes == 0 || cudaMalloc(&pointer, bytes) == cudaSuccess;
    }
};

__global__ void csr_spmv_kernel(const std::size_t* row_offsets,
                                const std::uint32_t* column_indices,
                                const double* values, const double* input,
                                double* output, std::size_t rows) {
    const std::size_t row = static_cast<std::size_t>(blockIdx.x) * blockDim.x
                          + threadIdx.x;
    if (row >= rows) return;
    double sum = 0.0;
    for (std::size_t index = row_offsets[row]; index < row_offsets[row + 1]; ++index)
        sum += values[index] * input[column_indices[index]];
    output[row] = sum;
}

bool checked_bytes(std::size_t count, std::size_t element_size,
                   std::size_t& bytes) noexcept {
    if (count > std::numeric_limits<std::size_t>::max() / element_size) return false;
    bytes = count * element_size;
    return true;
}

bool overlaps(const void* left, std::size_t left_bytes,
               const void* right, std::size_t right_bytes) noexcept {
    if (left_bytes == 0 || right_bytes == 0) return false;
    const auto l = reinterpret_cast<std::uintptr_t>(left);
    const auto r = reinterpret_cast<std::uintptr_t>(right);
    if (left == nullptr || right == nullptr
        || left_bytes > std::numeric_limits<std::uintptr_t>::max() - l
        || right_bytes > std::numeric_limits<std::uintptr_t>::max() - r)
        return true;
    return l < r + right_bytes && r < l + left_bytes;
}

} // namespace

bool cuda_spmv_available() noexcept {
    int count = 0;
    return cudaGetDeviceCount(&count) == cudaSuccess && count > 0;
}

CudaStatus csr_spmv_cuda(CsrMatrixView matrix, const double* input,
                         std::size_t input_size, double* output,
                         std::size_t output_size) noexcept {
    const Status validation = validate_csr(matrix, false);
    if (validation == Status::invalid_argument) return CudaStatus::invalid_argument;
    if (validation != Status::ok) return CudaStatus::invalid_structure;
    if (input_size != matrix.columns || output_size != matrix.rows)
        return CudaStatus::size_mismatch;
    if (input == nullptr || output == nullptr) return CudaStatus::invalid_argument;

    std::size_t offsets_bytes = 0, columns_bytes = 0, values_bytes = 0;
    std::size_t input_bytes = 0, output_bytes = 0;
    if (!checked_bytes(matrix.rows + 1, sizeof(std::size_t), offsets_bytes)
        || !checked_bytes(matrix.nonzeros, sizeof(std::uint32_t), columns_bytes)
        || !checked_bytes(matrix.nonzeros, sizeof(double), values_bytes)
        || !checked_bytes(input_size, sizeof(double), input_bytes)
        || !checked_bytes(output_size, sizeof(double), output_bytes))
        return CudaStatus::resource_limit;
    const std::size_t byte_parts[] = {offsets_bytes, columns_bytes, values_bytes,
                                      input_bytes, output_bytes};
    std::size_t total_bytes = 0;
    for (const std::size_t part : byte_parts) {
        if (part > kMaxCudaSpmvTransferBytes - total_bytes)
            return CudaStatus::resource_limit;
        total_bytes += part;
    }
    if (overlaps(input, input_bytes, output, output_bytes))
        return CudaStatus::invalid_argument;
    for (std::size_t i = 0; i < input_size; ++i)
        if (!std::isfinite(input[i])) return CudaStatus::invalid_argument;
    if (!cuda_spmv_available()) return CudaStatus::unavailable;

    DeviceBuffer d_offsets, d_columns, d_values, d_input, d_output;
    if (!d_offsets.allocate(offsets_bytes) || !d_columns.allocate(columns_bytes)
        || !d_values.allocate(values_bytes) || !d_input.allocate(input_bytes)
        || !d_output.allocate(output_bytes))
        return CudaStatus::runtime_error;

    if (cudaMemcpy(d_offsets.pointer, matrix.row_offsets, offsets_bytes,
                   cudaMemcpyHostToDevice) != cudaSuccess
        || (columns_bytes != 0 && cudaMemcpy(d_columns.pointer, matrix.column_indices,
                   columns_bytes, cudaMemcpyHostToDevice) != cudaSuccess)
        || (values_bytes != 0 && cudaMemcpy(d_values.pointer, matrix.values,
                   values_bytes, cudaMemcpyHostToDevice) != cudaSuccess)
        || cudaMemcpy(d_input.pointer, input, input_bytes,
                   cudaMemcpyHostToDevice) != cudaSuccess)
        return CudaStatus::runtime_error;

    constexpr unsigned int kThreads = 256;
    const auto blocks = static_cast<unsigned int>((matrix.rows + kThreads - 1) / kThreads);
    csr_spmv_kernel<<<blocks, kThreads>>>(
        static_cast<const std::size_t*>(d_offsets.pointer),
        static_cast<const std::uint32_t*>(d_columns.pointer),
        static_cast<const double*>(d_values.pointer),
        static_cast<const double*>(d_input.pointer),
        static_cast<double*>(d_output.pointer), matrix.rows);
    if (cudaGetLastError() != cudaSuccess || cudaDeviceSynchronize() != cudaSuccess)
        return CudaStatus::runtime_error;

    // Stage into temporary host storage only after the device operation has
    // completed. Validate all values before committing caller-visible output.
    // This bounded host allocation is avoided in the CPU path entirely.
    double* staged = new (std::nothrow) double[output_size];
    if (staged == nullptr) return CudaStatus::resource_limit;
    const cudaError_t copied = cudaMemcpy(staged, d_output.pointer, output_bytes,
                                          cudaMemcpyDeviceToHost);
    if (copied != cudaSuccess) {
        delete[] staged;
        return CudaStatus::runtime_error;
    }
    for (std::size_t i = 0; i < output_size; ++i) {
        if (!std::isfinite(staged[i])) {
            delete[] staged;
            return CudaStatus::numeric_overflow;
        }
    }
    for (std::size_t i = 0; i < output_size; ++i) output[i] = staged[i];
    delete[] staged;
    return CudaStatus::ok;
}

} // namespace nvlink::math_fabric::sparse
