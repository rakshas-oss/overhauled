// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#pragma once

#include "adi_server.h"
#include "broker_protocol.h"
#include "nvlink_placement.h"

#include <atomic>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nvlink::wasm {
class WasmSandboxManager;
}

namespace nvlink::broker {

class NumaPayloadArena;

struct BrokerServiceConfig {
    std::size_t backlog_threshold = 32;
    std::size_t max_inflight_per_gpu = 1024;
    bool force_cpu_fallback = false;
    // Backend dispatch (runs before Placer). CPU-first defaults.
    BackendKind default_backend = BackendKind::Cpu;
    std::size_t gpu_offload_threshold_bytes = 1024 * 1024;
    uint64_t gpu_offload_threshold_flops = 0;
    bool npu_enabled = false;
    std::shared_ptr<NpuExecutor> npu_executor = nullptr;
    // Optional model-backed executors. The QNN GPU path is separate from the
    // CUDA/NVLink topology because an integrated Adreno device has no CUDA ID.
    std::shared_ptr<NpuExecutor> qnn_gpu_executor = nullptr;
    std::shared_ptr<NpuExecutor> qnn_npu_cpu_executor = nullptr;
    std::shared_ptr<NpuExecutor> qnn_gpu_cpu_executor = nullptr;
    // Test/simulation hooks: >=0 builds a synthetic GPU topology instead of
    // detecting hardware; gpu_compute_fn overrides the GPU compute kernel.
    int synthetic_gpu_count = -1;
    nvlink::adi::GpuComputeFn gpu_compute_fn = nullptr;
    uint32_t simulated_latency_ms = 0;
    ProtocolLimits protocol_limits{};
    // Bounded, reusable virtual arenas used only for explicit BRK2 placement.
    std::size_t numa_payload_arena_bytes_per_node = 4U * 1024U * 1024U;
    std::size_t numa_payload_arena_bytes_total = 16U * 1024U * 1024U;
    std::shared_ptr<nvlink::wasm::WasmSandboxManager> wasm_manager = nullptr;
};

class BrokerService {
public:
    explicit BrokerService(const BrokerServiceConfig& config = {});

    BrokerResponse handle_request(const BrokerRequest& request);

    bool has_gpu_topology() const noexcept;
    int gpu_count() const noexcept;

    std::shared_ptr<nvlink::wasm::WasmSandboxManager> wasm_manager() const noexcept;

private:
    friend struct BrokerServiceTestAccess;
    int get_or_assign_client_id(const std::string& source);
    BrokerResponse run_on_gpu(const BrokerRequest& request, const std::vector<double>& input);
    BrokerResponse handle_geospatial_frame_request(const BrokerRequest& request) const;
    BrokerResponse handle_media_stream_request(const BrokerRequest& request) const;
    BrokerResponse handle_wasm_task_request(const BrokerRequest& request);
    BrokerResponse handle_wasm_lifecycle_request(const BrokerRequest& request);

    BrokerServiceConfig config_;
    bool use_gpu_placement_ = false;
    std::unique_ptr<GpuTopology> topology_;
    std::unique_ptr<Placer> placer_;
    std::vector<std::size_t> gpu_inflight_;
    // Payload-weighted load used only for placement; request count remains the admission limit.
    std::vector<std::size_t> gpu_weighted_inflight_;
    mutable std::mutex inflight_mutex_;

    mutable std::mutex client_mutex_;
    static constexpr std::size_t kMaxTrackedSources = 16384;
    std::list<std::pair<std::string, int>> client_lru_;
    std::unordered_map<std::string, std::list<std::pair<std::string, int>>::iterator> source_to_client_;
    std::unordered_set<int> active_client_ids_;
    std::atomic<int> next_client_id_{1};

    std::shared_ptr<nvlink::wasm::WasmSandboxManager> wasm_manager_;
    // The arena is constructed only for an explicit placement request on the
    // generic compute path; WASM composition and ordinary requests never touch it.
    std::once_flag numa_payload_arena_once_;
    std::shared_ptr<NumaPayloadArena> numa_payload_arena_;
};

} // namespace nvlink::broker
