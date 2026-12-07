// SPDX-License-Identifier: MIT
#include "sparse_lanczos_cuda.h"

#if !defined(NVLINK_SPARSE_HAS_CUDA)
namespace nvlink::math_fabric::sparse {
CudaStatus cuda_lanczos_largest_eigenpair(
    CsrMatrixView, const CudaLanczosOptions&, double*, std::size_t,
    LanczosResult& result) noexcept {
    result = {};
    return CudaStatus::unavailable;
}
} // namespace nvlink::math_fabric::sparse
#endif
