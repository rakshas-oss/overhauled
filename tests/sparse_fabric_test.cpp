// SPDX-License-Identifier: MIT
#include "sparse_fabric.h"

#include <array>

using namespace nvlink::math_fabric::sparse;

int main() {
    // Symmetric 6x6 CSR matrix with nonuniform row work.
    const std::array<std::size_t, 7> offsets{{0, 2, 5, 8, 11, 14, 16}};
    const std::array<std::uint32_t, 16> columns{{
        0, 1, 0, 1, 2, 1, 2, 3, 2, 3, 4, 3, 4, 5, 4, 5
    }};
    const std::array<double, 16> values{{
        2, -1, -1, 2, -1, -1, 2, -1, -1, 2, -1, -1, 2, -1, -1, 2
    }};
    const CsrMatrixView matrix{offsets.data(), columns.data(), values.data(), 6, 6, 16};

    std::array<FabricDevice, 2> devices{{
        {DeviceKind::cuda_gpu, 0, 1U << 20, 1.0, true, true, true, true, true},
        {DeviceKind::npu, 1, 1U << 20, 2.0, true, true, true, true, true}
    }};
    FabricPlanOptions options;
    options.krylov_vectors = 4;

    std::array<FabricPartition, 2> partitions{};
    FabricPlan plan;
    if (plan_sparse_lanczos_fabric(matrix, devices.data(), devices.size(),
        options, partitions.data(), partitions.size(), plan) != FabricStatus::ok)
        return 1;
    if (plan.partition_count != 2 || plan.transfer_mode != TransferMode::peer_to_peer
        || plan.total_work_units != 22) return 2;
    if (partitions[0].row_begin != 0 || partitions[0].row_end != partitions[1].row_begin
        || partitions[1].row_end != matrix.rows) return 3;
    if (partitions[0].nonzero_begin != 0
        || partitions[0].nonzero_end != partitions[1].nonzero_begin
        || partitions[1].nonzero_end != matrix.nonzeros) return 4;
    if (partitions[0].row_end != 2 || partitions[1].row_end != 6) return 15;
    if (partitions[0].kind != DeviceKind::cuda_gpu
        || partitions[1].kind != DeviceKind::npu) return 5;

    // No silent inclusion of an NPU that lacks deterministic FP64 reductions.
    auto unsupported = devices;
    unsupported[1].supports_deterministic_reduction = false;
    const auto before = partitions;
    if (plan_sparse_lanczos_fabric(matrix, unsupported.data(), unsupported.size(),
        options, partitions.data(), partitions.size(), plan)
        != FabricStatus::unsupported_device) return 6;
    if (plan.partition_count != 2) return 16;
    for (std::size_t i = 0; i < partitions.size(); ++i)
        if (partitions[i].row_begin != before[i].row_begin
            || partitions[i].row_end != before[i].row_end
            || partitions[i].required_memory_bytes != before[i].required_memory_bytes) return 7;

    // Bounded host staging is explicit and capacity checked.
    auto staged = devices;
    for (auto& device : staged) {
        device.supports_peer_transfer = false;
        device.supports_bounded_host_staging = true;
    }
    options.allow_host_staging = true;
    options.max_host_staging_bytes = 2 * matrix.rows * sizeof(double);
    if (plan_sparse_lanczos_fabric(matrix, staged.data(), staged.size(),
        options, partitions.data(), partitions.size(), plan) != FabricStatus::ok)
        return 8;
    if (plan.transfer_mode != TransferMode::bounded_host_staging
        || plan.host_staging_bytes != options.max_host_staging_bytes) return 9;

    options.max_host_staging_bytes -= 1;
    if (plan_sparse_lanczos_fabric(matrix, staged.data(), staged.size(),
        options, partitions.data(), partitions.size(), plan)
        != FabricStatus::insufficient_staging) return 10;

    // Insufficient device memory is rejected before publishing any partition.
    options.allow_host_staging = false;
    staged[1].supports_peer_transfer = true;
    staged[0].supports_peer_transfer = true;
    staged[0].memory_budget_bytes = 1;
    const auto sentinel = partitions;
    if (plan_sparse_lanczos_fabric(matrix, staged.data(), staged.size(),
        options, partitions.data(), partitions.size(), plan)
        != FabricStatus::insufficient_memory) return 11;
    for (std::size_t i = 0; i < partitions.size(); ++i)
        if (partitions[i].row_begin != sentinel[i].row_begin
            || partitions[i].row_end != sentinel[i].row_end
            || partitions[i].required_memory_bytes != sentinel[i].required_memory_bytes) return 12;

    // A backend without cross-device reductions cannot join a Lanczos group.
    staged = devices;
    staged[1].supports_cross_device_reduction = false;
    if (plan_sparse_lanczos_fabric(matrix, staged.data(), staged.size(),
        options, partitions.data(), partitions.size(), plan)
        != FabricStatus::unsupported_device) return 13;

    // Caller-provided partition capacity is checked.
    if (plan_sparse_lanczos_fabric(matrix, devices.data(), devices.size(),
        options, partitions.data(), 1, plan) != FabricStatus::output_too_small)
        return 14;

    return 0;
}
