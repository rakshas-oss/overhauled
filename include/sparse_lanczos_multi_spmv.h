// SPDX-License-Identifier: MIT
// Opt-in bounded multi-device sparse matrix/vector product.
#pragma once

#include "sparse_lanczos_partition.h"

#include <atomic>

namespace nvlink::math_fabric::sparse {

// Executes one row-partitioned SpMV across the supplied CUDA topology.
// Devices are visited in stable topology order; each owns a disjoint contiguous
// row range. The implementation intentionally serializes device submissions
// in this first increment: it bounds peak host/device resources and makes
// aggregation order explicit. Output is unchanged on any failure.
CudaStatus csr_spmv_multi_cuda(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    const CudaLanczosDeviceTopology& topology,
    std::size_t max_device_bytes,
    const std::atomic_bool* cancellation = nullptr) noexcept;

} // namespace nvlink::math_fabric::sparse
