// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_cuda.h"

using namespace nvlink::math_fabric::sparse;

int main() {
    CudaLanczosDeviceTopology topology{};
    topology.device_count = 99;
    if (!cuda_spmv_available()) return 77;
    if (cuda_lanczos_query_device_topology(&topology) != CudaStatus::ok)
        return 1;
    if (topology.device_count == 0
        || topology.device_count > kMaxCudaLanczosDevices) return 2;

    for (std::size_t i = 0; i < topology.device_count; ++i) {
        const auto& device = topology.devices[i];
        if (device.ordinal != static_cast<int>(i)
            || device.compute_major <= 0 || device.multiprocessors <= 0
            || device.global_memory_bytes == 0) return 3;
        if (topology.peer_access[i][i] != 1) return 4;
        for (std::size_t j = 0; j < topology.device_count; ++j)
            if (topology.peer_access[i][j] > 1) return 5;
    }

    // Null output is rejected without requiring or mutating a topology object.
    if (cuda_lanczos_query_device_topology(nullptr)
        != CudaStatus::invalid_argument) return 6;
    return 0;
}
