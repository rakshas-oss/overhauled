// SPDX-License-Identifier: MIT
#include "sparse_lanczos_multi_spmv.h"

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
    const std::size_t offsets[] = {0, 1, 2};
    const std::uint32_t columns[] = {0, 1};
    const double values[] = {1.0, 1.0};
    const double input[] = {2.0, 3.0};
    double output[] = {9.0, 9.0};
    const CsrMatrixView matrix{offsets, columns, values, 2, 2, 2};
    if (csr_spmv_multi_cuda(matrix, input, 2, output, 2, topology, 1024)
        != CudaStatus::unavailable) return 4;
    if (output[0] != 9.0 || output[1] != 9.0) return 5;
    if (csr_spmv_multi_cuda_concurrent(
            matrix, input, 2, output, 2, topology, 1024, 2048)
        != CudaStatus::unavailable) return 6;
    if (output[0] != 9.0 || output[1] != 9.0) return 7;
#endif
    return 0;
}
