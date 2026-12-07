// SPDX-License-Identifier: MIT
// Capability-gated multi-device planning for sparse Math Fabric workloads.
#pragma once

#include "sparse_eigen.h"
#include "sparse_lanczos.h"

#include <cstddef>
#include <cstdint>

namespace nvlink::math_fabric::sparse {

enum class DeviceKind : std::uint8_t { cuda_gpu, npu };
enum class TransferMode : std::uint8_t { peer_to_peer, bounded_host_staging };

enum class FabricStatus : std::uint8_t {
    ok = 0,
    invalid_argument,
    invalid_matrix,
    unsupported_device,
    insufficient_memory,
    insufficient_staging,
    output_too_small,
    arithmetic_overflow
};

constexpr std::size_t kMaxFabricDevices = 16;
constexpr std::size_t kMaxFabricKrylovBasisBytes = 32U * 1024U * 1024U;

// Values are reported by a real initialized backend. relative_throughput is
// advisory, normalized, and must come from measurement; the planner does not
// benchmark devices or infer vendor capabilities.
struct FabricDevice {
    DeviceKind kind{DeviceKind::cuda_gpu};
    int ordinal{-1};
    std::size_t memory_budget_bytes{0};
    double relative_throughput{1.0};
    bool supports_fp64_csr_spmv{false};
    bool supports_deterministic_reduction{false};
    bool supports_cross_device_reduction{false};
    bool supports_peer_transfer{false};
    bool supports_bounded_host_staging{false};
};

struct FabricPlanOptions {
    std::size_t krylov_vectors{0};
    std::size_t max_host_staging_bytes{0};
    bool allow_host_staging{false};
};

struct FabricPartition {
    DeviceKind kind{DeviceKind::cuda_gpu};
    int ordinal{-1};
    std::size_t row_begin{0};
    std::size_t row_end{0};
    std::size_t nonzero_begin{0};
    std::size_t nonzero_end{0};
    std::size_t required_memory_bytes{0};
};

struct FabricPlan {
    TransferMode transfer_mode{TransferMode::peer_to_peer};
    std::size_t partition_count{0};
    std::size_t host_staging_bytes{0};
    std::size_t total_work_units{0};
};

// Deterministic contiguous row partitioning. Every selected device must
// explicitly support FP64 CSR SpMV and deterministic reductions. Multi-device
// execution additionally requires cross-device reductions and either peer
// transfer on every device or explicitly permitted bounded host staging.
// This creates a validated plan only; it does not launch kernels or claim that
// a CUDA/NPU runtime adapter is present.
FabricStatus plan_sparse_lanczos_fabric(
    CsrMatrixView matrix,
    const FabricDevice* devices, std::size_t device_count,
    const FabricPlanOptions& options,
    FabricPartition* partitions, std::size_t partition_capacity,
    FabricPlan& plan) noexcept;

} // namespace nvlink::math_fabric::sparse
