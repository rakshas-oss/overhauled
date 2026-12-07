// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_cuda.h"

#if !defined(NVLINK_SPARSE_HAS_CUDA)
namespace nvlink::math_fabric::sparse {
CudaStatus cuda_lanczos_query_device_topology(
    CudaLanczosDeviceTopology* topology) noexcept {
    if (topology == nullptr) return CudaStatus::invalid_argument;
    return CudaStatus::unavailable;
}
} // namespace nvlink::math_fabric::sparse
#endif
