// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_session.h"
#include "sparse_lanczos_multi.h"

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
CudaStatus cuda_lanczos_multi_spmv_session_create(
    CsrMatrixView, const CudaLanczosDeviceTopology&, std::size_t,
    std::size_t, MultiGpuSpmvSession**) noexcept {
    return CudaStatus::unavailable;
}
CudaStatus cuda_lanczos_multi_spmv_session_apply(
    MultiGpuSpmvSession* session, const double*, std::size_t, double*, std::size_t,
    const std::atomic_bool*) noexcept {
    return session == nullptr ? CudaStatus::invalid_argument
                              : CudaStatus::unavailable;
}
CudaStatus cuda_lanczos_multi_spmv_session_destroy(
    MultiGpuSpmvSession** session) noexcept {
    if (!session) return CudaStatus::invalid_argument;
    return *session == nullptr ? CudaStatus::ok : CudaStatus::unavailable;
}
CudaStatus cuda_lanczos_multi_largest_eigenpair(
    CsrMatrixView, const CudaLanczosDeviceTopology&,
    const MultiGpuLanczosOptions&, double*, std::size_t,
    LanczosResult&, const std::atomic_bool*) noexcept {
    return CudaStatus::unavailable;
}
} // namespace nvlink::math_fabric::sparse
#endif
