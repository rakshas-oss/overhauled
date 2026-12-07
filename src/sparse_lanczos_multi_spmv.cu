// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_session.h"

#include <cuda_runtime.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <cstring>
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

// A per-device resource set. The destructor is a best-effort safety net;
// normal success paths call release() and check every CUDA cleanup result.
struct ConcurrentDevice {
    int ordinal{-1};
    cudaStream_t stream{nullptr};
    DeviceBuffer offsets, columns, values, input, output;

    bool release() noexcept {
        if (ordinal < 0) return true;
        if (cudaSetDevice(ordinal) != cudaSuccess) return false;
        bool ok = true;
        if (stream && cudaStreamSynchronize(stream) != cudaSuccess) ok = false;
        auto free_buffer = [&ok](DeviceBuffer& buffer) {
            if (buffer.pointer) {
                if (cudaFree(buffer.pointer) == cudaSuccess)
                    buffer.pointer = nullptr;
                else
                    ok = false;
            }
        };
        free_buffer(output);
        free_buffer(input);
        free_buffer(values);
        free_buffer(columns);
        free_buffer(offsets);
        if (stream && cudaStreamDestroy(stream) == cudaSuccess)
            stream = nullptr;
        else if (stream)
            ok = false;
        if (!stream && !output.pointer && !input.pointer && !values.pointer
            && !columns.pointer && !offsets.pointer)
            ordinal = -1;
        return ok;
    }
    ~ConcurrentDevice() { (void)release(); }
};
struct PinnedHost {
    double* pointer{nullptr};
    ~PinnedHost() { if (pointer) (void)cudaFreeHost(pointer); }
};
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
        std::size_t local_offsets_bytes = 0, local_columns_bytes = 0;
        std::size_t local_values_bytes = 0, local_output_bytes = 0;
        if (!product(rows + 1, sizeof(std::size_t), local_offsets_bytes)
            || !product(nnz, sizeof(std::uint32_t), local_columns_bytes)
            || !product(nnz, sizeof(double), local_values_bytes)
            || !product(rows, sizeof(double), local_output_bytes))
            return CudaStatus::resource_limit;
        for (std::size_t i = 0; i <= rows; ++i)
            local_offsets[i] = matrix.row_offsets[part.first_row + i]
                             - part.first_nonzero;

        {
            DeviceBuffer d_offsets, d_columns, d_values, d_input, d_output;
            if (!d_offsets.allocate(local_offsets_bytes)
                || !d_columns.allocate(local_columns_bytes)
                || !d_values.allocate(local_values_bytes)
                || !d_input.allocate(input_bytes)
                || !d_output.allocate(local_output_bytes))
                return CudaStatus::resource_limit;
            if (cudaMemcpy(d_offsets.pointer, local_offsets.get(), local_offsets_bytes,
                           cudaMemcpyHostToDevice) != cudaSuccess
                || (local_columns_bytes && cudaMemcpy(d_columns.pointer,
                    matrix.column_indices + part.first_nonzero, local_columns_bytes,
                    cudaMemcpyHostToDevice) != cudaSuccess)
                || (local_values_bytes && cudaMemcpy(d_values.pointer,
                    matrix.values + part.first_nonzero, local_values_bytes,
                    cudaMemcpyHostToDevice) != cudaSuccess)
                || cudaMemcpy(d_input.pointer, input, input_bytes,
                              cudaMemcpyHostToDevice) != cudaSuccess)
                return CudaStatus::runtime_error;
            constexpr unsigned threads = 256;
            const std::size_t blocks_wide = (rows - 1) / threads + 1;
            if (blocks_wide > std::numeric_limits<unsigned>::max())
                return CudaStatus::resource_limit;
            partition_spmv<<<static_cast<unsigned>(blocks_wide), threads>>>(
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
    if (cudaSetDevice(restore.previous) != cudaSuccess)
        return CudaStatus::runtime_error;
    restore.valid = false;
    for (std::size_t i = 0; i < matrix.rows; ++i)
        if (!std::isfinite(staged[i])) return CudaStatus::numeric_overflow;
    for (std::size_t i = 0; i < matrix.rows; ++i) output[i] = staged[i];
    return CudaStatus::ok;
}

CudaStatus csr_spmv_multi_cuda_concurrent(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    const CudaLanczosDeviceTopology& topology, std::size_t max_device_bytes,
    std::size_t max_total_device_bytes,
    const std::atomic_bool* cancellation) noexcept {
    if (!input || !output || input_size != matrix.columns
        || output_size != matrix.rows || max_device_bytes == 0
        || max_total_device_bytes == 0)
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
    if (output_bytes > kMaxCudaSpmvTransferBytes)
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

    std::size_t total_device_bytes = 0;
    for (std::size_t p = 0; p < partition_count; ++p) {
        if (partitions[p].required_bytes
            > std::numeric_limits<std::size_t>::max() - total_device_bytes)
            return CudaStatus::resource_limit;
        total_device_bytes += partitions[p].required_bytes;
    }
    if (total_device_bytes > max_total_device_bytes)
        return CudaStatus::resource_limit;

    PinnedHost host_output;
    if (cudaHostAlloc(reinterpret_cast<void**>(&host_output.pointer),
                      output_bytes, cudaHostAllocPortable) != cudaSuccess)
        return CudaStatus::resource_limit;

    ActiveDeviceRestore restore;
    if (!restore.valid) return CudaStatus::runtime_error;
    ConcurrentDevice devices[kMaxCudaLanczosDevices]{};

    // Submit each partition to its own device stream. H2D copies are bounded
    // and synchronous; kernels and pinned D2H copies remain queued concurrently
    // on independent devices while later partitions are prepared.
    for (std::size_t p = 0; p < partition_count; ++p) {
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return CudaStatus::cancelled;
        const auto& part = partitions[p];
        auto& device = devices[p];
        device.ordinal = part.device_ordinal;
        if (cudaSetDevice(device.ordinal) != cudaSuccess)
            return CudaStatus::runtime_error;
        if (cudaStreamCreateWithFlags(&device.stream, cudaStreamNonBlocking)
            != cudaSuccess)
            return CudaStatus::runtime_error;

        const std::size_t rows = part.row_count;
        const std::size_t nnz = part.nonzero_count;
        std::size_t local_offsets_bytes = 0, local_columns_bytes = 0;
        std::size_t local_values_bytes = 0, local_output_bytes = 0;
        if (!product(rows + 1, sizeof(std::size_t), local_offsets_bytes)
            || !product(nnz, sizeof(std::uint32_t), local_columns_bytes)
            || !product(nnz, sizeof(double), local_values_bytes)
            || !product(rows, sizeof(double), local_output_bytes))
            return CudaStatus::resource_limit;
        std::unique_ptr<std::size_t[]> local_offsets(
            new (std::nothrow) std::size_t[rows + 1]);
        if (!local_offsets) return CudaStatus::resource_limit;
        for (std::size_t i = 0; i <= rows; ++i)
            local_offsets[i] = matrix.row_offsets[part.first_row + i]
                             - part.first_nonzero;

        if (!device.offsets.allocate(local_offsets_bytes)
            || !device.columns.allocate(local_columns_bytes)
            || !device.values.allocate(local_values_bytes)
            || !device.input.allocate(input_bytes)
            || !device.output.allocate(local_output_bytes))
            return CudaStatus::resource_limit;
        if (cudaMemcpy(device.offsets.pointer, local_offsets.get(),
                       local_offsets_bytes, cudaMemcpyHostToDevice) != cudaSuccess
            || (local_columns_bytes && cudaMemcpy(device.columns.pointer,
                matrix.column_indices + part.first_nonzero, local_columns_bytes,
                cudaMemcpyHostToDevice) != cudaSuccess)
            || (local_values_bytes && cudaMemcpy(device.values.pointer,
                matrix.values + part.first_nonzero, local_values_bytes,
                cudaMemcpyHostToDevice) != cudaSuccess)
            || cudaMemcpy(device.input.pointer, input, input_bytes,
                          cudaMemcpyHostToDevice) != cudaSuccess)
            return CudaStatus::runtime_error;

        constexpr unsigned threads = 256;
        const std::size_t blocks_wide = (rows - 1) / threads + 1;
        if (blocks_wide > std::numeric_limits<unsigned>::max())
            return CudaStatus::resource_limit;
        partition_spmv<<<static_cast<unsigned>(blocks_wide), threads, 0,
                         device.stream>>>(
            static_cast<const std::size_t*>(device.offsets.pointer),
            static_cast<const std::uint32_t*>(device.columns.pointer),
            static_cast<const double*>(device.values.pointer),
            static_cast<const double*>(device.input.pointer),
            static_cast<double*>(device.output.pointer), rows);
        if (cudaGetLastError() != cudaSuccess)
            return CudaStatus::runtime_error;
        if (cudaMemcpyAsync(host_output.pointer + part.first_row,
                            device.output.pointer, local_output_bytes,
                            cudaMemcpyDeviceToHost, device.stream) != cudaSuccess)
            return CudaStatus::runtime_error;
    }

    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return CudaStatus::cancelled;
    for (std::size_t p = 0; p < partition_count; ++p) {
        if (cudaSetDevice(devices[p].ordinal) != cudaSuccess
            || cudaStreamSynchronize(devices[p].stream) != cudaSuccess)
            return CudaStatus::runtime_error;
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return CudaStatus::cancelled;
    }

    // Check cleanup explicitly before restoring the caller's CUDA context and
    // committing the staged result. Destructors remain a failure-path fallback.
    for (std::size_t p = 0; p < partition_count; ++p)
        if (!devices[p].release()) return CudaStatus::runtime_error;
    if (cudaSetDevice(restore.previous) != cudaSuccess)
        return CudaStatus::runtime_error;
    restore.valid = false;

    for (std::size_t i = 0; i < matrix.rows; ++i)
        if (!std::isfinite(host_output.pointer[i]))
            return CudaStatus::numeric_overflow;
    for (std::size_t i = 0; i < matrix.rows; ++i)
        output[i] = host_output.pointer[i];
    return CudaStatus::ok;
}

struct MultiGpuSpmvSession {
    std::size_t rows{0};
    std::size_t columns{0};
    std::size_t input_bytes{0};
    std::size_t output_bytes{0};
    std::size_t partition_count{0};
    CudaLanczosRowPartition partitions[kMaxCudaLanczosDevices]{};
    ConcurrentDevice devices[kMaxCudaLanczosDevices]{};
    double* host_input{nullptr};
    double* host_output{nullptr};
    bool poisoned{false};

    ~MultiGpuSpmvSession() {
        if (host_output) (void)cudaFreeHost(host_output);
        if (host_input) (void)cudaFreeHost(host_input);
    }
};

CudaStatus cuda_lanczos_multi_spmv_session_create(
    CsrMatrixView matrix, const CudaLanczosDeviceTopology& topology,
    std::size_t max_device_bytes, std::size_t max_total_device_bytes,
    MultiGpuSpmvSession** session) noexcept {
    if (!session || *session || max_device_bytes == 0
        || max_total_device_bytes == 0)
        return CudaStatus::invalid_argument;
    if (validate_csr(matrix, true) != Status::ok)
        return CudaStatus::invalid_structure;

    std::size_t input_bytes = 0, output_bytes = 0, pinned_bytes = 0;
    if (!product(matrix.columns, sizeof(double), input_bytes)
        || !product(matrix.rows, sizeof(double), output_bytes)
        || input_bytes > std::numeric_limits<std::size_t>::max() - output_bytes)
        return CudaStatus::resource_limit;
    pinned_bytes = input_bytes + output_bytes;
    if (pinned_bytes > kMaxCudaSpmvTransferBytes)
        return CudaStatus::resource_limit;

    CudaLanczosRowPartition partitions[kMaxCudaLanczosDevices]{};
    std::size_t partition_count = 0;
    const auto planned = cuda_lanczos_plan_row_partitions(
        matrix, topology, max_device_bytes, partitions,
        kMaxCudaLanczosDevices, partition_count);
    if (planned != CudaStatus::ok) return planned;

    std::size_t total_device_bytes = 0;
    for (std::size_t p = 0; p < partition_count; ++p) {
        if (partitions[p].required_bytes
            > std::numeric_limits<std::size_t>::max() - total_device_bytes)
            return CudaStatus::resource_limit;
        total_device_bytes += partitions[p].required_bytes;
    }
    if (total_device_bytes > max_total_device_bytes)
        return CudaStatus::resource_limit;

    ActiveDeviceRestore restore;
    if (!restore.valid) return CudaStatus::runtime_error;
    std::unique_ptr<MultiGpuSpmvSession> staged(
        new (std::nothrow) MultiGpuSpmvSession());
    if (!staged) return CudaStatus::resource_limit;
    staged->rows = matrix.rows;
    staged->columns = matrix.columns;
    staged->input_bytes = input_bytes;
    staged->output_bytes = output_bytes;
    staged->partition_count = partition_count;
    for (std::size_t p = 0; p < partition_count; ++p)
        staged->partitions[p] = partitions[p];

    if (cudaHostAlloc(reinterpret_cast<void**>(&staged->host_input),
                      input_bytes, cudaHostAllocPortable) != cudaSuccess
        || cudaHostAlloc(reinterpret_cast<void**>(&staged->host_output),
                         output_bytes, cudaHostAllocPortable) != cudaSuccess)
        return CudaStatus::resource_limit;

    for (std::size_t p = 0; p < partition_count; ++p) {
        const auto& part = partitions[p];
        auto& device = staged->devices[p];
        device.ordinal = part.device_ordinal;
        if (cudaSetDevice(device.ordinal) != cudaSuccess)
            return CudaStatus::runtime_error;
        if (cudaStreamCreateWithFlags(&device.stream, cudaStreamNonBlocking)
            != cudaSuccess)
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
        std::unique_ptr<std::size_t[]> local_offsets(
            new (std::nothrow) std::size_t[rows + 1]);
        if (!local_offsets) return CudaStatus::resource_limit;
        for (std::size_t i = 0; i <= rows; ++i)
            local_offsets[i] = matrix.row_offsets[part.first_row + i]
                             - part.first_nonzero;

        if (!device.offsets.allocate(offsets_bytes)
            || !device.columns.allocate(columns_bytes)
            || !device.values.allocate(values_bytes)
            || !device.input.allocate(input_bytes)
            || !device.output.allocate(local_output_bytes))
            return CudaStatus::resource_limit;
        if (cudaMemcpy(device.offsets.pointer, local_offsets.get(),
                       offsets_bytes, cudaMemcpyHostToDevice) != cudaSuccess
            || (columns_bytes && cudaMemcpy(device.columns.pointer,
                matrix.column_indices + part.first_nonzero, columns_bytes,
                cudaMemcpyHostToDevice) != cudaSuccess)
            || (values_bytes && cudaMemcpy(device.values.pointer,
                matrix.values + part.first_nonzero, values_bytes,
                cudaMemcpyHostToDevice) != cudaSuccess))
            return CudaStatus::runtime_error;
    }

    if (cudaSetDevice(restore.previous) != cudaSuccess)
        return CudaStatus::runtime_error;
    restore.valid = false;
    *session = staged.release();
    return CudaStatus::ok;
}

CudaStatus cuda_lanczos_multi_spmv_session_apply(
    MultiGpuSpmvSession* session, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    const std::atomic_bool* cancellation) noexcept {
    if (!session || !input || !output || session->poisoned
        || input_size != session->columns || output_size != session->rows)
        return CudaStatus::invalid_argument;
    if (overlaps(input, session->input_bytes, output, session->output_bytes))
        return CudaStatus::invalid_argument;
    for (std::size_t i = 0; i < input_size; ++i)
        if (!std::isfinite(input[i])) return CudaStatus::numeric_overflow;
    if (cancellation && cancellation->load(std::memory_order_relaxed))
        return CudaStatus::cancelled;

    std::memcpy(session->host_input, input, session->input_bytes);
    ActiveDeviceRestore restore;
    if (!restore.valid) return CudaStatus::runtime_error;
    std::size_t submitted = 0;
    bool was_cancelled = false;
    bool failed = false;
    for (std::size_t p = 0; p < session->partition_count; ++p) {
        if (cancellation && cancellation->load(std::memory_order_relaxed)) {
            was_cancelled = true;
            break;
        }
        const auto& part = session->partitions[p];
        auto& device = session->devices[p];
        if (cudaSetDevice(device.ordinal) != cudaSuccess) {
            failed = true;
            break;
        }
        // Count this stream as touched before enqueueing so even a failed
        // subsequent submission drains any earlier queued copy.
        submitted = p + 1;
        if (cudaMemcpyAsync(device.input.pointer, session->host_input,
                session->input_bytes, cudaMemcpyHostToDevice,
                device.stream) != cudaSuccess) {
            failed = true;
            break;
        }
        constexpr unsigned threads = 256;
        const std::size_t blocks_wide = (part.row_count - 1) / threads + 1;
        if (blocks_wide > std::numeric_limits<unsigned>::max()) {
            failed = true;
            break;
        }
        partition_spmv<<<static_cast<unsigned>(blocks_wide), threads, 0,
                         device.stream>>>(
            static_cast<const std::size_t*>(device.offsets.pointer),
            static_cast<const std::uint32_t*>(device.columns.pointer),
            static_cast<const double*>(device.values.pointer),
            static_cast<const double*>(device.input.pointer),
            static_cast<double*>(device.output.pointer), part.row_count);
        if (cudaGetLastError() != cudaSuccess
            || cudaMemcpyAsync(session->host_output + part.first_row,
                device.output.pointer, part.row_count * sizeof(double),
                cudaMemcpyDeviceToHost, device.stream) != cudaSuccess) {
            failed = true;
            break;
        }
    }

    // Drain every submitted stream before returning, including cancellation
    // and submission failures, so pinned staging remains valid and reusable.
    for (std::size_t p = 0; p < submitted; ++p) {
        auto& device = session->devices[p];
        if (cudaSetDevice(device.ordinal) != cudaSuccess
            || cudaStreamSynchronize(device.stream) != cudaSuccess)
            failed = true;
    }
    if (failed) {
        session->poisoned = true;
        return CudaStatus::runtime_error;
    }
    if (was_cancelled || submitted != session->partition_count)
        return CudaStatus::cancelled;
    if (cudaSetDevice(restore.previous) != cudaSuccess)
        return CudaStatus::runtime_error;
    restore.valid = false;

    for (std::size_t i = 0; i < session->rows; ++i)
        if (!std::isfinite(session->host_output[i]))
            return CudaStatus::numeric_overflow;
    std::memcpy(output, session->host_output, session->output_bytes);
    return CudaStatus::ok;
}

CudaStatus cuda_lanczos_multi_spmv_session_destroy(
    MultiGpuSpmvSession** session) noexcept {
    if (!session) return CudaStatus::invalid_argument;
    if (!*session) return CudaStatus::ok;
    auto* value = *session;
    ActiveDeviceRestore restore;
    if (!restore.valid) return CudaStatus::runtime_error;
    for (std::size_t p = 0; p < value->partition_count; ++p)
        if (!value->devices[p].release())
            return CudaStatus::runtime_error;
    if (cudaSetDevice(restore.previous) != cudaSuccess)
        return CudaStatus::runtime_error;
    restore.valid = false;
    if (value->host_output) {
        if (cudaFreeHost(value->host_output) != cudaSuccess)
            return CudaStatus::runtime_error;
        value->host_output = nullptr;
    }
    if (value->host_input) {
        if (cudaFreeHost(value->host_input) != cudaSuccess)
            return CudaStatus::runtime_error;
        value->host_input = nullptr;
    }
    delete value;
    *session = nullptr;
    return CudaStatus::ok;
}

} // namespace nvlink::math_fabric::sparse
