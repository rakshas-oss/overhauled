// SPDX-License-Identifier: MIT
// Deterministic, bounded row partition planning for multi-GPU sparse execution.
#pragma once

#include "sparse_lanczos_multi_cuda.h"

namespace nvlink::math_fabric::sparse {

struct CudaLanczosRowPartition {
    int device_ordinal{0};
    std::size_t first_row{0};
    std::size_t row_count{0};
    std::size_t first_nonzero{0};
    std::size_t nonzero_count{0};
    std::size_t required_bytes{0};
};

// Plans contiguous CSR row ranges in stable device-ordinal order. The budget
// applies independently to each device and includes its local CSR slice,
// full input vector, and local output vector. This is planning only: it does
// not allocate, transfer, enable peer access, launch kernels, or change CUDA
// device state. The caller's output array is unchanged on failure.
CudaStatus cuda_lanczos_plan_row_partitions(
    CsrMatrixView matrix, const CudaLanczosDeviceTopology& topology,
    std::size_t max_device_bytes,
    CudaLanczosRowPartition* partitions,
    std::size_t partition_capacity,
    std::size_t& partition_count) noexcept;

} // namespace nvlink::math_fabric::sparse
