// SPDX-License-Identifier: MIT
#include "sparse_lanczos_partition.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace nvlink::math_fabric::sparse {
namespace {
bool multiply(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) return false;
    out = a * b;
    return true;
}
bool add(std::size_t value, std::size_t& total) noexcept {
    if (value > std::numeric_limits<std::size_t>::max() - total) return false;
    total += value;
    return true;
}
bool bytes_for(CsrMatrixView matrix, std::size_t rows,
               std::size_t nonzeros, std::size_t& bytes) noexcept {
    std::size_t offsets = 0, columns = 0, values = 0, input = 0, output = 0;
    if (!multiply(rows + 1, sizeof(std::size_t), offsets)
        || !multiply(nonzeros, sizeof(std::uint32_t), columns)
        || !multiply(nonzeros, sizeof(double), values)
        || !multiply(matrix.columns, sizeof(double), input)
        || !multiply(rows, sizeof(double), output)) return false;
    bytes = 0;
    return add(offsets, bytes) && add(columns, bytes) && add(values, bytes)
        && add(input, bytes) && add(output, bytes);
}
} // namespace

CudaStatus cuda_lanczos_plan_row_partitions(
    CsrMatrixView matrix, const CudaLanczosDeviceTopology& topology,
    std::size_t max_device_bytes, CudaLanczosRowPartition* partitions,
    std::size_t partition_capacity, std::size_t& partition_count) noexcept {
    if (partitions == nullptr || max_device_bytes == 0
        || topology.device_count == 0
        || topology.device_count > kMaxCudaLanczosDevices)
        return CudaStatus::invalid_argument;
    if (validate_csr(matrix, true) != Status::ok)
        return CudaStatus::invalid_structure;
    const std::size_t count = std::min(topology.device_count, matrix.rows);
    if (partition_capacity < count) return CudaStatus::resource_limit;

    std::uint64_t total_weight = 0;
    for (std::size_t i = 0; i < topology.device_count; ++i) {
        const auto& device = topology.devices[i];
        if (device.ordinal < 0 || device.multiprocessors <= 0
            || device.global_memory_bytes == 0)
            return CudaStatus::invalid_argument;
        for (std::size_t j = 0; j < i; ++j)
            if (topology.devices[j].ordinal == device.ordinal)
                return CudaStatus::invalid_argument;
        if (i < count) {
            const auto weight = static_cast<std::uint64_t>(device.multiprocessors);
            if (weight > std::numeric_limits<std::uint64_t>::max() - total_weight)
                return CudaStatus::resource_limit;
            total_weight += weight;
        }
    }
    if (total_weight == 0) return CudaStatus::invalid_argument;

    CudaLanczosRowPartition staged[kMaxCudaLanczosDevices]{};
    std::size_t first_row = 0;
    std::uint64_t cumulative_weight = 0;
    for (std::size_t i = 0; i < count; ++i) {
        cumulative_weight += static_cast<std::uint64_t>(
            topology.devices[i].multiprocessors);
        std::size_t end_row = matrix.rows;
        if (i + 1 < count) {
            const long double fraction = static_cast<long double>(cumulative_weight)
                                       / static_cast<long double>(total_weight);
            end_row = static_cast<std::size_t>(
                std::floor(fraction * static_cast<long double>(matrix.rows)));
            end_row = std::max(first_row + 1, end_row);
            end_row = std::min(end_row, matrix.rows - (count - i - 1));
        }
        const std::size_t first_nz = matrix.row_offsets[first_row];
        const std::size_t end_nz = matrix.row_offsets[end_row];
        std::size_t required = 0;
        if (!bytes_for(matrix, end_row - first_row, end_nz - first_nz, required))
            return CudaStatus::resource_limit;
        const auto device_budget = static_cast<std::size_t>(
            std::min<std::uint64_t>(topology.devices[i].global_memory_bytes,
                                    static_cast<std::uint64_t>(max_device_bytes)));
        if (required > device_budget) return CudaStatus::resource_limit;
        staged[i] = {topology.devices[i].ordinal, first_row, end_row - first_row,
                     first_nz, end_nz - first_nz, required};
        first_row = end_row;
    }
    for (std::size_t i = 0; i < count; ++i) partitions[i] = staged[i];
    partition_count = count;
    return CudaStatus::ok;
}
} // namespace nvlink::math_fabric::sparse
