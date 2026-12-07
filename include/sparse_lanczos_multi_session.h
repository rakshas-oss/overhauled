// SPDX-License-Identifier: MIT
// Persistent, bounded multi-GPU SpMV session for iterative sparse solvers.
#pragma once

#include "sparse_lanczos_multi_spmv.h"

namespace nvlink::math_fabric::sparse {

// Opaque session owns per-device CSR partitions, streams, vector buffers, and
// bounded pinned host staging. Create once per solve; apply reuses all device
// allocations. The caller retains ownership of the source matrix only during
// create; its contents are copied to the devices before create returns.
struct MultiGpuSpmvSession;

// Creates all resources transactionally. max_device_bytes is a per-device
// ceiling and max_total_device_bytes caps aggregate device allocations.
// Pinned host input/output staging together is capped at
// kMaxCudaSpmvTransferBytes. *session is unchanged on failure.
CudaStatus cuda_lanczos_multi_spmv_session_create(
    CsrMatrixView matrix, const CudaLanczosDeviceTopology& topology,
    std::size_t max_device_bytes, std::size_t max_total_device_bytes,
    MultiGpuSpmvSession** session) noexcept;

// Reuses resident CSR and device buffers for one SpMV. Input/output remain
// caller-owned; output is committed only after every device succeeds and the
// caller's active CUDA device is restored. A cancellation observed after
// submission drains all streams before returning and leaves output unchanged.
CudaStatus cuda_lanczos_multi_spmv_session_apply(
    MultiGpuSpmvSession* session, const double* input, std::size_t input_size,
    double* output, std::size_t output_size,
    const std::atomic_bool* cancellation = nullptr) noexcept;

// Releases resources. On cleanup failure the session pointer is retained so
// the caller can retry; on success it is set to nullptr.
CudaStatus cuda_lanczos_multi_spmv_session_destroy(
    MultiGpuSpmvSession** session) noexcept;

} // namespace nvlink::math_fabric::sparse
