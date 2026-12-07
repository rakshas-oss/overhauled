// SPDX-License-Identifier: MIT
#include "sparse_fabric.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace nvlink::math_fabric::sparse {
namespace {

bool checked_add(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (b > std::numeric_limits<std::size_t>::max() - a) return false;
    out = a + b;
    return true;
}

bool checked_mul(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) return false;
    out = a * b;
    return true;
}

bool range_overlaps(const void* a, std::size_t a_bytes,
                    const void* b, std::size_t b_bytes) noexcept {
    if (a_bytes == 0 || b_bytes == 0) return false;
    if (a == nullptr || b == nullptr) return true;
    const auto ab = reinterpret_cast<std::uintptr_t>(a);
    const auto bb = reinterpret_cast<std::uintptr_t>(b);
    if (a_bytes > std::numeric_limits<std::uintptr_t>::max() - ab
        || b_bytes > std::numeric_limits<std::uintptr_t>::max() - bb)
        return true;
    return ab < bb + b_bytes && bb < ab + a_bytes;
}

} // namespace

FabricStatus plan_sparse_lanczos_fabric(
    CsrMatrixView matrix,
    const FabricDevice* devices, std::size_t device_count,
    const FabricPlanOptions& options,
    FabricPartition* partitions, std::size_t partition_capacity,
    FabricPlan& plan) noexcept {
    if (devices == nullptr || partitions == nullptr || device_count == 0
        || device_count > kMaxFabricDevices || device_count > matrix.rows
        || partition_capacity < device_count || options.krylov_vectors == 0
        || options.krylov_vectors > kMaxLanczosIterations)
        return partition_capacity < device_count
            ? FabricStatus::output_too_small : FabricStatus::invalid_argument;

    if (validate_csr(matrix, true) != Status::ok)
        return FabricStatus::invalid_matrix;

    std::size_t devices_bytes = 0, partitions_bytes = 0;
    std::size_t offsets_bytes = 0, columns_bytes = 0, values_bytes = 0;
    if (!checked_mul(device_count, sizeof(FabricDevice), devices_bytes)
        || !checked_mul(device_count, sizeof(FabricPartition), partitions_bytes)
        || !checked_mul(matrix.rows + 1, sizeof(std::size_t), offsets_bytes)
        || !checked_mul(matrix.nonzeros, sizeof(std::uint32_t), columns_bytes)
        || !checked_mul(matrix.nonzeros, sizeof(double), values_bytes))
        return FabricStatus::arithmetic_overflow;

    if (range_overlaps(partitions, partitions_bytes, devices, devices_bytes)
        || range_overlaps(partitions, partitions_bytes, matrix.row_offsets, offsets_bytes)
        || range_overlaps(partitions, partitions_bytes, matrix.column_indices, columns_bytes)
        || range_overlaps(partitions, partitions_bytes, matrix.values, values_bytes)
        || range_overlaps(&plan, sizeof(plan), partitions, partitions_bytes)
        || range_overlaps(&plan, sizeof(plan), devices, devices_bytes)
        || range_overlaps(&plan, sizeof(plan), matrix.row_offsets, offsets_bytes)
        || range_overlaps(&plan, sizeof(plan), matrix.column_indices, columns_bytes)
        || range_overlaps(&plan, sizeof(plan), matrix.values, values_bytes))
        return FabricStatus::invalid_argument;

    long double throughput_sum = 0.0L;
    bool all_peer = true;
    bool all_host_staging = true;
    for (std::size_t i = 0; i < device_count; ++i) {
        const auto& device = devices[i];
        if (device.ordinal < 0 || device.memory_budget_bytes == 0
            || !std::isfinite(device.relative_throughput)
            || device.relative_throughput <= 0.0)
            return FabricStatus::invalid_argument;
        if (!device.supports_fp64_csr_spmv
            || !device.supports_deterministic_reduction)
            return FabricStatus::unsupported_device;
        if (device_count > 1 && !device.supports_cross_device_reduction)
            return FabricStatus::unsupported_device;
        all_peer = all_peer && device.supports_peer_transfer;
        all_host_staging = all_host_staging && device.supports_bounded_host_staging;
        throughput_sum += static_cast<long double>(device.relative_throughput);
        for (std::size_t j = 0; j < i; ++j) {
            if (devices[j].kind == device.kind && devices[j].ordinal == device.ordinal)
                return FabricStatus::invalid_argument;
        }
    }
    if (!std::isfinite(static_cast<double>(throughput_sum)) || throughput_sum <= 0.0L)
        return FabricStatus::arithmetic_overflow;

    FabricPlan staged_plan{};
    if (device_count > 1 && !all_peer) {
        if (!options.allow_host_staging || !all_host_staging)
            return FabricStatus::unsupported_device;
        std::size_t one_vector = 0;
        if (!checked_mul(matrix.rows, sizeof(double), one_vector)
            || !checked_mul(one_vector, 2, staged_plan.host_staging_bytes))
            return FabricStatus::arithmetic_overflow;
        if (staged_plan.host_staging_bytes > options.max_host_staging_bytes)
            return FabricStatus::insufficient_staging;
        staged_plan.transfer_mode = TransferMode::bounded_host_staging;
    } else {
        staged_plan.transfer_mode = TransferMode::peer_to_peer;
    }

    std::size_t basis_elements = 0, basis_bytes = 0, work_vector_bytes = 0;
    if (!checked_mul(matrix.rows, options.krylov_vectors, basis_elements)
        || !checked_mul(basis_elements, sizeof(double), basis_bytes)
        || basis_bytes > kMaxFabricKrylovBasisBytes
        || !checked_mul(matrix.rows, 3U * sizeof(double), work_vector_bytes))
        return FabricStatus::arithmetic_overflow;

    std::size_t total_work = 0;
    if (!checked_add(matrix.rows, matrix.nonzeros, total_work))
        return FabricStatus::arithmetic_overflow;
    staged_plan.total_work_units = total_work;

    FabricPartition staged[kMaxFabricDevices]{};
    std::size_t row_begin = 0;
    long double prefix_work = 0.0L;
    long double prefix_throughput = 0.0L;
    for (std::size_t i = 0; i < device_count; ++i) {
        std::size_t row_end = matrix.rows;
        if (i + 1 < device_count) {
            const long double target = static_cast<long double>(total_work)
                * (prefix_throughput + devices[i].relative_throughput)
                / throughput_sum;
            const std::size_t latest_end = matrix.rows - (device_count - i - 1);
            std::size_t candidate = row_begin + 1;
            row_end = candidate;
            long double best_distance = std::numeric_limits<long double>::max();
            while (candidate <= latest_end) {
                const long double candidate_work = prefix_work
                    + static_cast<long double>(candidate - row_begin)
                    + static_cast<long double>(matrix.row_offsets[candidate]
                                              - matrix.row_offsets[row_begin]);
                const long double distance = std::fabs(candidate_work - target);
                if (distance < best_distance) {
                    best_distance = distance;
                    row_end = candidate;
                } else if (candidate_work > target) {
                    break;
                }
                ++candidate;
            }
        }

        const std::size_t local_rows = row_end - row_begin;
        const std::size_t local_nnz = matrix.row_offsets[row_end]
                                    - matrix.row_offsets[row_begin];
        std::size_t local_offset_bytes = 0, local_column_bytes = 0;
        std::size_t local_value_bytes = 0, required = 0;
        if (!checked_mul(local_rows + 1, sizeof(std::size_t), local_offset_bytes)
            || !checked_mul(local_nnz, sizeof(std::uint32_t), local_column_bytes)
            || !checked_mul(local_nnz, sizeof(double), local_value_bytes)
            || !checked_add(local_offset_bytes, local_column_bytes, required)
            || !checked_add(required, local_value_bytes, required)
            || !checked_add(required, basis_bytes, required)
            || !checked_add(required, work_vector_bytes, required))
            return FabricStatus::arithmetic_overflow;
        if (required > devices[i].memory_budget_bytes)
            return FabricStatus::insufficient_memory;

        staged[i] = FabricPartition{devices[i].kind, devices[i].ordinal,
            row_begin, row_end, matrix.row_offsets[row_begin],
            matrix.row_offsets[row_end], required};
        prefix_work += static_cast<long double>(local_rows)
                     + static_cast<long double>(local_nnz);
        prefix_throughput += static_cast<long double>(devices[i].relative_throughput);
        row_begin = row_end;
    }

    if (row_begin != matrix.rows || prefix_work != static_cast<long double>(total_work))
        return FabricStatus::invalid_matrix;

    for (std::size_t i = 0; i < device_count; ++i) partitions[i] = staged[i];
    staged_plan.partition_count = device_count;
    plan = staged_plan;
    return FabricStatus::ok;
}

} // namespace nvlink::math_fabric::sparse
