// SPDX-License-Identifier: MIT
// Bounded CUDA device-topology discovery for multi-GPU sparse execution.
#pragma once

#include "sparse_eigen_cuda.h"

#include <cstdint>

namespace nvlink::math_fabric::sparse {

constexpr std::size_t kMaxCudaLanczosDevices = 16;

struct CudaLanczosDeviceInfo {
    int ordinal{0};
    int compute_major{0};
    int compute_minor{0};
    int multiprocessors{0};
    std::uint64_t global_memory_bytes{0};
};

struct CudaLanczosDeviceTopology {
    std::size_t device_count{0};
    CudaLanczosDeviceInfo devices[kMaxCudaLanczosDevices]{};
    // Directed capability: peer_access[i][j] means device i can directly
    // access device j. A true entry does not enable peer access or imply
    // that a later allocation/transfer will succeed.
    std::uint8_t peer_access[kMaxCudaLanczosDevices][kMaxCudaLanczosDevices]{};
};

// Takes a bounded, point-in-time snapshot without changing the active CUDA
// device, enabling peer access, creating streams, or retaining CUDA state.
// The caller's topology is unchanged on failure. More than the fixed device
// cap is rejected rather than silently truncated.
CudaStatus cuda_lanczos_query_device_topology(
    CudaLanczosDeviceTopology* topology) noexcept;

} // namespace nvlink::math_fabric::sparse
