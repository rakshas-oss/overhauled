// SPDX-License-Identifier: MIT
#include "sparse_lanczos_partition.h"

using namespace nvlink::math_fabric::sparse;

int main() {
    const std::size_t offsets[] = {0, 2, 5, 8, 11, 13};
    const std::uint32_t columns[] = {0, 1, 0, 1, 2, 1, 2, 3, 2, 3, 4, 3, 4};
    const double values[] = {2, 1, 1, 2, 1, 1, 2, 1, 1, 2, 1, 1, 2};
    const CsrMatrixView matrix{offsets, columns, values, 5, 5, 13};
    CudaLanczosDeviceTopology topology{};
    topology.device_count = 2;
    topology.devices[0] = {0, 8, 0, 10, 1U << 20};
    topology.devices[1] = {1, 8, 0, 20, 1U << 20};

    CudaLanczosRowPartition partitions[2]{};
    std::size_t count = 99;
    if (cuda_lanczos_plan_row_partitions(matrix, topology, 1U << 19,
            partitions, 2, count) != CudaStatus::ok) return 1;
    if (count != 2 || partitions[0].first_row != 0
        || partitions[0].row_count != 1 || partitions[1].first_row != 1
        || partitions[1].row_count != 4) return 2;
    if (partitions[0].first_nonzero != 0 || partitions[0].nonzero_count != 2
        || partitions[1].first_nonzero != 2 || partitions[1].nonzero_count != 11)
        return 3;
    if (partitions[0].required_bytes == 0 || partitions[1].required_bytes == 0)
        return 4;

    const auto saved = partitions[0];
    count = 77;
    if (cuda_lanczos_plan_row_partitions(matrix, topology, 1,
            partitions, 2, count) != CudaStatus::resource_limit) return 5;
    if (partitions[0].first_row != saved.first_row || count != 77) return 6;
    if (cuda_lanczos_plan_row_partitions(matrix, topology, 1U << 19,
            partitions, 1, count) != CudaStatus::resource_limit) return 7;
    if (cuda_lanczos_plan_row_partitions(matrix, topology, 1U << 19,
            nullptr, 2, count) != CudaStatus::invalid_argument) return 8;
    topology.devices[1].ordinal = topology.devices[0].ordinal;
    if (cuda_lanczos_plan_row_partitions(matrix, topology, 1U << 19,
            partitions, 2, count) != CudaStatus::invalid_argument) return 9;
    topology.devices[1].ordinal = 1;
    topology.devices[1].multiprocessors = 0;
    if (cuda_lanczos_plan_row_partitions(matrix, topology, 1U << 19,
            partitions, 2, count) != CudaStatus::invalid_argument) return 10;
    return 0;
}
