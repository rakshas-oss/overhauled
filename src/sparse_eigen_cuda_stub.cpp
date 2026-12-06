// SPDX-License-Identifier: MIT
#include "sparse_eigen_cuda.h"

#if !defined(NVLINK_SPARSE_HAS_CUDA)
namespace nvlink::math_fabric::sparse {
bool cuda_spmv_available() noexcept { return false; }

CudaStatus csr_spmv_cuda(CsrMatrixView, const double*, std::size_t,
                         double*, std::size_t) noexcept {
    return CudaStatus::unavailable;
}
} // namespace nvlink::math_fabric::sparse
#endif
