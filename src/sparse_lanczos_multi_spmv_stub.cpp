// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_spmv.h"

#if !defined(NVLINK_SPARSE_HAS_CUDA)
namespace nvlink::math_fabric::sparse {
CudaStatus csr_spmv_multi_cuda(
    CsrMatrixView, const double*, std::size_t, double*, std::size_t,
    const CudaLanczosDeviceTopology&, std::size_t,
    const std::atomic_bool*) noexcept {
    return CudaStatus::unavailable;
}
CudaStatus csr_spmv_multi_cuda_concurrent(
    CsrMatrixView, const double*, std::size_t, double*, std::size_t,
    const CudaLanczosDeviceTopology&, std::size_t, std::size_t,
    const std::atomic_bool*) noexcept {
    return CudaStatus::unavailable;
}
} // namespace nvlink::math_fabric::sparse
#endif
