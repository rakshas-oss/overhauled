// SPDX-License-Identifier: MIT
// Bounded correctness-first multi-GPU Lanczos solver.
#pragma once

#include "sparse_lanczos.h"
#include "sparse_lanczos_multi_session.h"

namespace nvlink::math_fabric::sparse {

constexpr std::size_t kMaxMultiGpuLanczosDeviceBytes =
    kMaxCudaLanczosDeviceBytes;

// The first multi-GPU solver keeps the Krylov basis and deterministic scalar
// reductions in bounded host workspace while the persistent multi-GPU session
// owns the partitioned CSR and performs each SpMV. This is an executable
// multi-GPU Lanczos implementation, but not yet a fully device-resident basis.
struct MultiGpuLanczosOptions {
    LanczosOptions lanczos{};
    std::size_t max_device_bytes{kMaxMultiGpuLanczosDeviceBytes};
    std::size_t max_total_device_bytes{2U * kMaxMultiGpuLanczosDeviceBytes};
};

CudaStatus cuda_lanczos_multi_largest_eigenpair(
    CsrMatrixView matrix, const CudaLanczosDeviceTopology& topology,
    const MultiGpuLanczosOptions& options,
    double* eigenvector, std::size_t eigenvector_size,
    LanczosResult& result,
    const std::atomic_bool* cancellation = nullptr) noexcept;

} // namespace nvlink::math_fabric::sparse
