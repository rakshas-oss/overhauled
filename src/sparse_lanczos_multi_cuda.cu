// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_cuda.h"

#include <cuda_runtime.h>

namespace nvlink::math_fabric::sparse {

CudaStatus cuda_lanczos_query_device_topology(
    CudaLanczosDeviceTopology* topology) noexcept {
    if (topology == nullptr) return CudaStatus::invalid_argument;

    int count = 0;
    const cudaError_t count_status = cudaGetDeviceCount(&count);
    if (count_status == cudaErrorNoDevice || count == 0) {
        (void)cudaGetLastError();
        return CudaStatus::unavailable;
    }
    if (count_status != cudaSuccess || count < 0)
        return CudaStatus::runtime_error;
    if (static_cast<std::size_t>(count) > kMaxCudaLanczosDevices)
        return CudaStatus::resource_limit;

    CudaLanczosDeviceTopology staged{};
    staged.device_count = static_cast<std::size_t>(count);
    for (int ordinal = 0; ordinal < count; ++ordinal) {
        cudaDeviceProp properties{};
        if (cudaGetDeviceProperties(&properties, ordinal) != cudaSuccess)
            return CudaStatus::runtime_error;
        auto& device = staged.devices[static_cast<std::size_t>(ordinal)];
        device.ordinal = ordinal;
        device.compute_major = properties.major;
        device.compute_minor = properties.minor;
        device.multiprocessors = properties.multiProcessorCount;
        device.global_memory_bytes =
            static_cast<std::uint64_t>(properties.totalGlobalMem);

        for (int peer = 0; peer < count; ++peer) {
            if (ordinal == peer) {
                staged.peer_access[ordinal][peer] = 1;
                continue;
            }
            int can_access = 0;
            if (cudaDeviceCanAccessPeer(&can_access, ordinal, peer) != cudaSuccess)
                return CudaStatus::runtime_error;
            staged.peer_access[ordinal][peer] = can_access != 0 ? 1 : 0;
        }
    }

    *topology = staged;
    return CudaStatus::ok;
}

} // namespace nvlink::math_fabric::sparse
