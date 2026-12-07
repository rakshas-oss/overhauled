// SPDX-License-Identifier: MIT
// Opt-in bounded multi-device sparse matrix/vector product.
#pragma once

#include "sparse_lanczos_partition.h"

#include <atomic>

namespace nvlink::math_fabric::sparse {

// Executes one row-partitioned SpMV across the supplied CUDA topology.
// Devices are visited in stable topology order; each owns a disjoint contiguous
// row range. This compatibility baseline serializes device submissions.
// Output is unchanged on any failure.
CudaStatus csr_spmv_multi_cuda(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    const CudaLanczosDeviceTopology& topology,
    std::size_t max_device_bytes,
    const std::atomic_bool* cancellation = nullptr) noexcept;

// Opt-in concurrent variant. It submits one stream per planned device and
// overlaps device kernels while retaining disjoint row ownership and fixed
// topology-order result assembly. max_device_bytes applies to each device;
// max_total_device_bytes caps the sum of all planned device allocations.
// It does not enable peer access or change Lanczos/crawler scheduling.
// Output is unchanged on failure or cancellation.
CudaStatus csr_spmv_multi_cuda_concurrent(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    const CudaLanczosDeviceTopology& topology,
    std::size_t max_device_bytes,
    std::size_t max_total_device_bytes,
    const std::atomic_bool* cancellation = nullptr) noexcept;

} // namespace nvlink::math_fabric::sparse
