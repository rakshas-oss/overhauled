// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_cuda.h"

using namespace nvlink::math_fabric::sparse;

int main() {
#if !defined(NVLINK_SPARSE_HAS_CUDA)
    CudaLanczosDeviceTopology topology{};
    topology.device_count = 7;
    if (cuda_lanczos_query_device_topology(&topology) != CudaStatus::unavailable)
        return 1;
    if (topology.device_count != 7) return 2;
    if (cuda_lanczos_query_device_topology(nullptr) != CudaStatus::invalid_argument)
        return 3;
#endif
    return 0;
}
