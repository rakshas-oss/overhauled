// SPDX-License-Identifier: MIT
// Optional device-resident single-GPU Lanczos solver.
#pragma once

#include "sparse_lanczos.h"
#include "sparse_eigen_cuda.h"

namespace nvlink::math_fabric::sparse {

constexpr std::size_t kMaxCudaLanczosDeviceBytes = 512U * 1024U * 1024U;

struct CudaLanczosOptions {
    LanczosOptions lanczos{};
    std::size_t max_device_bytes{kMaxCudaLanczosDeviceBytes};
};

// Device storage is internal and released before return. The CSR matrix,
// Krylov basis, work vectors, SpMV, and reorthogonalization remain on-device
// across iterations. Only scalar convergence values and the compact projected
// problem cross to the host. Output is unchanged on failure.
CudaStatus cuda_lanczos_largest_eigenpair(
    CsrMatrixView matrix, const CudaLanczosOptions& options,
    double* eigenvector, std::size_t eigenvector_size,
    LanczosResult& result) noexcept;

} // namespace nvlink::math_fabric::sparse
