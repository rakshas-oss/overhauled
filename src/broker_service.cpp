// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#include "broker_service.h"

#include "adi_server.h"
#include "geospatial_frame.h"
#include "media_stream.h"
#include "numa_payload_arena.h"
#include "wasm_sandbox.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstring>
#include <exception>
#include <limits>
#include <thread>

namespace nvlink::broker {
namespace {

std::vector<double> decode_payload_as_doubles(const uint8_t* payload, std::size_t payload_size) {
    if (payload_size % sizeof(double) != 0) {
        throw NVLinkError("payload must be a packed array of doubles");
    }
    std::vector<double> values(payload_size / sizeof(double), 0.0);
    static_assert(sizeof(double) == sizeof(uint64_t), "inference payload requires binary64 doubles");
    static_assert(std::numeric_limits<double>::is_iec559, "inference payload requires IEEE-754 doubles");
    for (std::size_t i = 0; i < values.size(); ++i) {
        uint64_t bits = 0;
        for (std::size_t byte = 0; byte < sizeof(double); ++byte) {
            bits = (bits << 8) | payload[i * sizeof(double) + byte];
        }
        std::memcpy(&values[i], &bits, sizeof(bits));
    }
    return values;
}

std::vector<double> decode_payload_as_doubles(const NumaPayloadArena::Lease& lease) {
    if (lease.size() % sizeof(double) != 0) {
        throw NVLinkError("payload must be a packed array of doubles");
    }
    std::vector<double> values(lease.size() / sizeof(double), 0.0);
    static_assert(sizeof(double) == sizeof(uint64_t), "inference payload requires binary64 doubles");
    static_assert(std::numeric_limits<double>::is_iec559, "inference payload requires IEEE-754 doubles");
    std::array<uint8_t, sizeof(double)> encoded{};
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!lease.copy_to(i * sizeof(double), encoded.data(), encoded.size())) {
            throw NVLinkError("NUMA payload lease could not read its complete segmented payload");
        }
        uint64_t bits = 0;
        for (const uint8_t byte : encoded) {
            bits = (bits << 8) | byte;
        }
        std::memcpy(&values[i], &bits, sizeof(bits));
    }
    return values;
}

std::vector<uint8_t> encode_doubles_as_payload(const std::vector<double>& values) {
    std::vector<uint8_t> payload(values.size() * sizeof(double));
    static_assert(sizeof(double) == sizeof(uint64_t), "inference payload requires binary64 doubles");
    static_assert(std::numeric_limits<double>::is_iec559, "inference payload requires IEEE-754 doubles");
    for (std::size_t i = 0; i < values.size(); ++i) {
        uint64_t bits = 0;
        std::memcpy(&bits, &values[i], sizeof(bits));
        for (std::size_t byte = 0; byte < sizeof(double); ++byte) {
            payload[i * sizeof(double) + byte] =
                static_cast<uint8_t>(bits >> ((sizeof(double) - byte - 1) * 8));
        }
    }
    return payload;
}

// CPU reference implementation of the generic compute kernel.
std::vector<double> cpu_compute(std::vector<double> values) {
    for (double& value : values) {
        value *= 2.0;
    }
    return values;
}

bool supports_numa_payload_placement(const std::string& kind) {
    return kind != nvlink::geospatial::kGeospatialFrameKind &&
           kind != nvlink::media::kMediaStreamKind &&
           kind != nvlink::wasm::kWasmTaskKind &&
           kind != nvlink::wasm::kWasmLifecycleKind &&
           kind != nvlink::wasm::kWasmLifecyclePrepareKind &&
           kind != nvlink::wasm::kWasmLifecycleDrainKind &&
           kind != nvlink::wasm::kWasmLifecycleReleaseKind &&
           kind != nvlink::wasm::kWasmLifecycleQueryKind;
}

} // namespace

BrokerService::BrokerService(const BrokerServiceConfig& config)
    : config_(config) {
    const int gpu_total = (config_.synthetic_gpu_count >= 0) ? config_.synthetic_gpu_count
                                                            : get_gpu_count();
    if (!config_.force_cpu_fallback && gpu_total > 0) {
        topology_ = std::make_unique<GpuTopology>(
            config_.synthetic_gpu_count >= 0 ? GpuTopology::synthetic(gpu_total)
                                             : GpuTopology::detect());
        placer_ = std::make_unique<Placer>(*topology_, config_.backlog_threshold);
        use_gpu_placement_ = true;
        gpu_inflight_.assign(static_cast<std::size_t>(topology_->num_gpus()), 0);
        gpu_weighted_inflight_.assign(static_cast<std::size_t>(topology_->num_gpus()), 0);
    }

    if (config_.wasm_manager != nullptr) {
        wasm_manager_ = config_.wasm_manager;
    } else {
        nvlink::wasm::WasmSandboxManager::GpuSelectorFn selector = nullptr;
        if (use_gpu_placement_) {
            selector = [this](const std::string& source, int32_t target_gpu) -> int32_t {
                if (target_gpu >= 0) {
                    return target_gpu;
                }
                const int client_id = get_or_assign_client_id(source);
                return placer_->place(client_id, [this](int gpu) {
                    std::lock_guard<std::mutex> lock(inflight_mutex_);
                    return gpu_weighted_inflight_[static_cast<std::size_t>(gpu)];
                });
            };
        }
        wasm_manager_ = std::make_shared<nvlink::wasm::WasmSandboxManager>(
            config_.force_cpu_fallback || !use_gpu_placement_, selector);
    }
}

BrokerResponse BrokerService::handle_request(const BrokerRequest& request) {
    BrokerResponse response;
    response.task_id = request.task_id;

    const auto started = std::chrono::steady_clock::now();
    std::string validation_error;
    if (!validate_request(request, &validation_error, config_.protocol_limits)) {
        response.status = TaskStatus::Rejected;
        response.error = validation_error;
        return response;
    }

    const auto deadline = started + std::chrono::milliseconds(request.timeout_ms);

    std::optional<PlacementResult> placement_result;
    std::unique_ptr<NumaPayloadArena::Lease> placement_lease;
    const uint8_t* compute_payload_data = request.payload.data();
    const std::size_t compute_payload_size = request.payload.size();
    if (request.locality_placement.has_value()) {
        const PlacementIntent& intent = *request.locality_placement;
        if (!supports_numa_payload_placement(request.kind)) {
            placement_result = PlacementResult{
                intent.mode == PlacementMode::Prefer
                    ? PlacementOutcome::Fallback : PlacementOutcome::Rejected,
                std::nullopt,
                PlacementReason::UnsupportedScope
            };
        } else {
            try {
                // This once-only initialization is reached only by an explicit
                // placement directive on the generic compute path. WASM
                // lifecycle/task composition returns through the unsupported
                // scope branch above and does not construct or call the arena.
                std::call_once(numa_payload_arena_once_, [this]() {
                    numa_payload_arena_ = std::make_shared<NumaPayloadArena>(
                        config_.numa_payload_arena_bytes_per_node,
                        config_.numa_payload_arena_bytes_total);
                });
                if (numa_payload_arena_ != nullptr) {
                    auto allocation = numa_payload_arena_->allocate(
                        request.payload.data(), request.payload.size(), intent);
                    placement_result = allocation.result;
                    placement_lease = std::move(allocation.lease);
                    if (placement_lease != nullptr && placement_lease->data() != nullptr) {
                        compute_payload_data = placement_lease->data();
                    }
                } else {
                    placement_result = PlacementResult{
                        intent.mode == PlacementMode::Prefer
                            ? PlacementOutcome::Fallback : PlacementOutcome::Rejected,
                        std::nullopt,
                        PlacementReason::AllocatorUnavailable
                    };
                }
            } catch (...) {
                placement_result = PlacementResult{
                    intent.mode == PlacementMode::Prefer
                        ? PlacementOutcome::Fallback : PlacementOutcome::Rejected,
                    std::nullopt,
                    PlacementReason::AllocatorUnavailable
                };
            }
        }

        if (intent.mode != PlacementMode::Prefer &&
            (!placement_result.has_value() ||
             placement_result->outcome != PlacementOutcome::Honored)) {
            response.status = TaskStatus::Rejected;
            response.error = "mandatory NUMA payload placement could not be verified; refusing unplaced allocation";
            response.locality_placement_result = placement_result;
            return response;
        }
    }

    const auto finish_response = [&](BrokerResponse result) {
        const auto ended = std::chrono::steady_clock::now();
        result.latency_ms = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(ended - started).count());
        if (placement_result.has_value()) {
            result.locality_placement_result = placement_result;
        }
        if (ended >= deadline) {
            result.status = TaskStatus::Timeout;
            result.result.clear();
            result.error = "request timed out";
        }
        return result;
    };

    if (config_.simulated_latency_ms > 0) {
        const auto simulated_end = std::chrono::steady_clock::now() +
                                   std::chrono::milliseconds(config_.simulated_latency_ms);
        std::this_thread::sleep_until(std::min(simulated_end, deadline));
        if (std::chrono::steady_clock::now() >= deadline) {
            return finish_response(response);
        }
    }

    if (request.kind == nvlink::geospatial::kGeospatialFrameKind) {
        return finish_response(handle_geospatial_frame_request(request));
    }

    if (request.kind == nvlink::media::kMediaStreamKind) {
        return finish_response(handle_media_stream_request(request));
    }

    if (request.kind == nvlink::wasm::kWasmTaskKind) {
        return finish_response(handle_wasm_task_request(request));
    }

    if (request.kind == nvlink::wasm::kWasmLifecycleKind ||
        request.kind == nvlink::wasm::kWasmLifecyclePrepareKind ||
        request.kind == nvlink::wasm::kWasmLifecycleDrainKind ||
        request.kind == nvlink::wasm::kWasmLifecycleReleaseKind ||
        request.kind == nvlink::wasm::kWasmLifecycleQueryKind) {
        return finish_response(handle_wasm_lifecycle_request(request));
    }

    BackendPolicy policy;
    policy.default_backend = config_.default_backend;
    policy.gpu_offload_threshold_bytes = config_.gpu_offload_threshold_bytes;
    policy.gpu_offload_threshold_flops = config_.gpu_offload_threshold_flops;
    policy.force_cpu = config_.force_cpu_fallback || request.worker_class == WorkerClass::ExactCpu ||
                       request.worker_class == WorkerClass::Control;
    policy.gpu_available = use_gpu_placement_ ||
        (config_.qnn_gpu_executor != nullptr && config_.qnn_gpu_executor->available());
    policy.npu_available = config_.npu_enabled && config_.npu_executor != nullptr &&
                           config_.npu_executor->available();
    // Wire-carried device preference (BRK2 field 10) fills in the profile
    // that the BRK1/BRK2 wire format otherwise cannot carry. Without this,
    // a YuKKi-OS inference task arriving over the wire always looked
    // profile-less and could never select the NPU. "cpu" is an explicit
    // CPU request, not just a default.
    std::optional<TaskProfile> effective_profile = request.profile;
    bool fallback_safe = request.profile.has_value() && request.profile->fallback_safe;
    if (!effective_profile.has_value() && request.worker_class_explicit) {
        TaskProfile derived;
        derived.estimated_bytes = request.payload.size();
        switch (request.worker_class) {
            case WorkerClass::Control:
            case WorkerClass::ExactCpu:
                policy.force_cpu = true;
                break;
            case WorkerClass::Inference:
                derived.is_inference = true;
                effective_profile = derived;
                break;
            case WorkerClass::Throughput:
                derived.is_data_parallel = true;
                effective_profile = derived;
                break;
            case WorkerClass::RealtimeSpatial:
                // Spatial latency is expressed by its isolated worker pool and
                // affinity hints. Backend dispatch remains CPU unless the
                // directive also includes an explicit device preference.
                break;
        }
    }

    // A wire-carried backend preference refines the YuKKi worker class; it
    // does not replace the class or its queue/NUMA policy.
    if (request.device_preference == "npu") {
        TaskProfile p = effective_profile.value_or(TaskProfile{});
        p.is_inference = true;
        p.is_data_parallel = false;
        p.estimated_bytes = request.payload.size();
        p.fallback_safe = true;
        effective_profile = p;
        fallback_safe = true;
    } else if (request.device_preference == "gpu") {
        TaskProfile p = effective_profile.value_or(TaskProfile{});
        p.is_data_parallel = true;
        p.is_inference = false;
        // An explicit BRK2 GPU preference is a placement request, not an
        // automatic heuristic candidate. Preserve the broker's normal
        // threshold for inferred/profile-less work, but let an explicit
        // preference reach the GPU when one is available. force_cpu and
        // exact-CPU policy still take precedence in select_backend().
        p.estimated_bytes = std::max(
            request.payload.size(), policy.gpu_offload_threshold_bytes);
        p.fallback_safe = true;
        effective_profile = p;
        fallback_safe = true;
    } else if (request.device_preference == "cpu") {
        policy.force_cpu = true;
    }
    const BackendKind backend = select_backend(policy, effective_profile);

    std::shared_ptr<NpuExecutor> qnn_cpu_executor;
    if (request.device_preference == "gpu" ||
        (request.device_preference.empty() && backend == BackendKind::Gpu)) {
        qnn_cpu_executor = config_.qnn_gpu_cpu_executor;
    } else if (request.device_preference == "npu" ||
               (request.device_preference.empty() && backend == BackendKind::Npu)) {
        qnn_cpu_executor = config_.qnn_npu_cpu_executor;
    } else if (effective_profile.has_value() && effective_profile->is_inference) {
        qnn_cpu_executor = config_.qnn_npu_cpu_executor != nullptr
            ? config_.qnn_npu_cpu_executor : config_.qnn_gpu_cpu_executor;
    }
    const bool qnn_model_task = qnn_cpu_executor != nullptr &&
        ((effective_profile.has_value() && effective_profile->is_inference) ||
         request.device_preference == "gpu" || request.device_preference == "npu");

    try {
        const std::vector<double> input = placement_lease != nullptr
            ? (placement_lease->data() != nullptr
                ? decode_payload_as_doubles(placement_lease->data(), placement_lease->size())
                : decode_payload_as_doubles(*placement_lease))
            : decode_payload_as_doubles(compute_payload_data, compute_payload_size);

        const auto run_model_on_cpu = [&]() {
            response.result = encode_doubles_as_payload(qnn_cpu_executor->run(input));
            response.status = TaskStatus::Ok;
            response.backend = BackendKind::Cpu;
            response.selected_gpu = -1;
            return response;
        };

        if (backend == BackendKind::Gpu) {
            BrokerResponse gpu_response;
            if (config_.qnn_gpu_executor != nullptr && config_.qnn_gpu_executor->available()) {
                gpu_response.task_id = request.task_id;
                gpu_response.backend = BackendKind::Gpu;
                gpu_response.selected_gpu = -1; // Integrated Adreno has no CUDA device ordinal.
                try {
                    gpu_response.result = encode_doubles_as_payload(
                        config_.qnn_gpu_executor->run(input));
                    gpu_response.status = TaskStatus::Ok;
                } catch (const std::exception& ex) {
                    gpu_response.status = TaskStatus::Error;
                    gpu_response.error = ex.what();
                }
            } else {
                gpu_response = run_on_gpu(request, input);
            }
            if (gpu_response.status == TaskStatus::Ok || !fallback_safe) {
                return finish_response(std::move(gpu_response));
            }
            response.fell_back_to_cpu = true;
            if (qnn_model_task && qnn_cpu_executor != nullptr &&
                qnn_cpu_executor->available()) {
                response = run_model_on_cpu();
                response.fell_back_to_cpu = true;
                return finish_response(std::move(response));
            }
        } else if (backend == BackendKind::Npu) {
            try {
                response.result = encode_doubles_as_payload(config_.npu_executor->run(input));
                response.status = TaskStatus::Ok;
                response.backend = BackendKind::Npu;
                return finish_response(std::move(response));
            } catch (const std::exception& ex) {
                if (!fallback_safe) {
                    response.status = TaskStatus::Error;
                    response.error = ex.what();
                    response.backend = BackendKind::Npu;
                    return finish_response(std::move(response));
                }
                response.fell_back_to_cpu = true;
                if (qnn_model_task && qnn_cpu_executor != nullptr &&
                    qnn_cpu_executor->available()) {
                    response = run_model_on_cpu();
                    response.fell_back_to_cpu = true;
                    return finish_response(std::move(response));
                }
            }
        }

        // CPU baseline: also the safe fallback for failed accelerator dispatch.
        if (qnn_model_task && qnn_cpu_executor != nullptr &&
            qnn_cpu_executor->available()) {
            response.result = encode_doubles_as_payload(qnn_cpu_executor->run(input));
            response.status = TaskStatus::Ok;
            response.backend = BackendKind::Cpu;
            response.selected_gpu = -1;
            return finish_response(std::move(response));
        }
        response.status = TaskStatus::Ok;
        response.backend = BackendKind::Cpu;
        response.selected_gpu = -1;
        response.result = encode_doubles_as_payload(cpu_compute(input));
    } catch (const std::exception& ex) {
        response.status = TaskStatus::Error;
        response.error = ex.what();
    }

    return finish_response(std::move(response));
}

BrokerResponse BrokerService::run_on_gpu(const BrokerRequest& request,
                                         const std::vector<double>& input) {
    BrokerResponse response;
    response.task_id = request.task_id;
    response.backend = BackendKind::Gpu;

    int selected_gpu = -1;
    try {
        const int client_id = get_or_assign_client_id(request.source);
        selected_gpu = placer_->place(client_id, [this](int gpu) {
            std::lock_guard<std::mutex> lock(inflight_mutex_);
            return gpu_weighted_inflight_[static_cast<std::size_t>(gpu)];
        });
        response.selected_gpu = selected_gpu;

        const std::size_t weight = std::max<std::size_t>(
            1, request.payload.size() / 65536 +
                   (request.payload.size() % 65536 != 0 ? 1 : 0));
        {
            std::lock_guard<std::mutex> lock(inflight_mutex_);
            std::size_t& inflight = gpu_inflight_[static_cast<std::size_t>(selected_gpu)];
            if (inflight >= config_.max_inflight_per_gpu) {
                response.status = TaskStatus::Rejected;
                response.error = "selected GPU queue is at capacity";
                return response;
            }
            ++inflight;
            gpu_weighted_inflight_[static_cast<std::size_t>(selected_gpu)] += weight;
        }

        struct InflightGuard {
            std::mutex& mutex;
            std::vector<std::size_t>& counts;
            std::vector<std::size_t>& weighted;
            std::size_t gpu;
            std::size_t weight;
            ~InflightGuard() {
                std::lock_guard<std::mutex> lock(mutex);
                if (counts[gpu] > 0) --counts[gpu];
                weighted[gpu] = weighted[gpu] >= weight ? weighted[gpu] - weight : 0;
            }
        } guard{inflight_mutex_, gpu_inflight_, gpu_weighted_inflight_,
                static_cast<std::size_t>(selected_gpu), weight};

        const std::vector<double> output = config_.gpu_compute_fn
                                               ? config_.gpu_compute_fn(input, selected_gpu)
                                               : nvlink::adi::default_gpu_compute(input, selected_gpu);
        response.status = TaskStatus::Ok;
        response.result = encode_doubles_as_payload(output);
    } catch (const std::exception& ex) {
        response.status = TaskStatus::Error;
        response.error = ex.what();
    } catch (...) {
        response.status = TaskStatus::Error;
        response.error = "GPU executor threw a non-standard exception";
    }
    return response;
}

bool BrokerService::has_gpu_topology() const noexcept {
    return use_gpu_placement_;
}

int BrokerService::gpu_count() const noexcept {
    if (topology_ == nullptr) {
        return 0;
    }
    return topology_->num_gpus();
}

BrokerResponse BrokerService::handle_geospatial_frame_request(const BrokerRequest& request) const {
    BrokerResponse response;
    response.task_id = request.task_id;

    nvlink::geospatial::GeospatialFrame frame;
    std::string decode_error;
    if (!nvlink::geospatial::decode_nxr1_frame(
            request.payload, &frame, &decode_error, config_.protocol_limits.max_payload_bytes)) {
        response.status = TaskStatus::Rejected;
        response.error = decode_error;
        return response;
    }

    // Acknowledge the validated frame by echoing it back, letting callers
    // confirm an end-to-end round trip without additional side effects.
    std::string encode_error;
    std::vector<uint8_t> encoded;
    if (!nvlink::geospatial::encode_nxr1_frame(
            frame, &encoded, &encode_error, config_.protocol_limits.max_payload_bytes)) {
        response.status = TaskStatus::Error;
        response.error = encode_error;
        return response;
    }

    response.status = TaskStatus::Ok;
    response.result = std::move(encoded);
    return response;
}

BrokerResponse BrokerService::handle_media_stream_request(const BrokerRequest& request) const {
    BrokerResponse response;
    response.task_id = request.task_id;

    nvlink::media::MediaStreamFrame frame;
    std::string decode_error;
    if (!nvlink::media::decode_media_stream_frame(
            request.payload, &frame, &decode_error, config_.protocol_limits.max_payload_bytes,
            config_.protocol_limits.max_string_bytes)) {
        response.status = TaskStatus::Rejected;
        response.error = decode_error;
        return response;
    }

    std::string encode_error;
    std::vector<uint8_t> encoded;
    if (!nvlink::media::encode_media_stream_frame(
            frame, &encoded, &encode_error, config_.protocol_limits.max_payload_bytes,
            config_.protocol_limits.max_string_bytes)) {
        response.status = TaskStatus::Error;
        response.error = encode_error;
        return response;
    }

    response.status = TaskStatus::Ok;
    response.result = std::move(encoded);
    return response;
}

BrokerResponse BrokerService::handle_wasm_task_request(const BrokerRequest& request) {
    BrokerResponse response;
    response.task_id = request.task_id;

    nvlink::wasm::WasmTaskRequest wasm_req;
    std::string decode_error;
    nvlink::wasm::WasmLimits limits;
    limits.max_payload_bytes = config_.protocol_limits.max_payload_bytes;
    limits.max_frame_bytes = config_.protocol_limits.max_frame_bytes;
    limits.max_string_bytes = config_.protocol_limits.max_string_bytes;

    if (!nvlink::wasm::decode_wasm_task_request(request.payload, &wasm_req, &decode_error, limits)) {
        response.status = TaskStatus::Rejected;
        response.error = "failed to decode WASM task request: " + decode_error;
        return response;
    }

    const nvlink::wasm::WasmTaskResponse wasm_resp = wasm_manager_->handle_task(wasm_req);

    std::string encode_error;
    std::vector<uint8_t> encoded_resp;
    if (!nvlink::wasm::encode_wasm_task_response(wasm_resp, &encoded_resp, &encode_error, limits)) {
        response.status = TaskStatus::Error;
        response.error = "failed to encode WASM task response: " + encode_error;
        return response;
    }

    switch (wasm_resp.status) {
        case nvlink::wasm::WasmTaskStatus::Ok:
            response.status = TaskStatus::Ok;
            break;
        case nvlink::wasm::WasmTaskStatus::Timeout:
            response.status = TaskStatus::Timeout;
            break;
        case nvlink::wasm::WasmTaskStatus::Rejected:
        case nvlink::wasm::WasmTaskStatus::ModuleDraining:
        case nvlink::wasm::WasmTaskStatus::ModuleNotFound:
        case nvlink::wasm::WasmTaskStatus::VersionMismatch:
            response.status = TaskStatus::Rejected;
            break;
        default:
            response.status = TaskStatus::Error;
            break;
    }

    response.selected_gpu = wasm_resp.selected_gpu;
    response.result = std::move(encoded_resp);
    response.error = wasm_resp.error;
    return response;
}

BrokerResponse BrokerService::handle_wasm_lifecycle_request(const BrokerRequest& request) {
    BrokerResponse response;
    response.task_id = request.task_id;

    nvlink::wasm::WasmLifecycleRequest wasm_req;
    std::string decode_error;
    nvlink::wasm::WasmLimits limits;
    limits.max_payload_bytes = config_.protocol_limits.max_payload_bytes;
    limits.max_frame_bytes = config_.protocol_limits.max_frame_bytes;
    limits.max_string_bytes = config_.protocol_limits.max_string_bytes;

    if (!nvlink::wasm::decode_wasm_lifecycle_request(request.payload, &wasm_req, &decode_error, limits)) {
        response.status = TaskStatus::Rejected;
        response.error = "failed to decode WASM lifecycle request: " + decode_error;
        return response;
    }

    if (request.kind == nvlink::wasm::kWasmLifecyclePrepareKind) {
        wasm_req.action = nvlink::wasm::WasmLifecycleAction::Prepare;
    } else if (request.kind == nvlink::wasm::kWasmLifecycleDrainKind) {
        wasm_req.action = nvlink::wasm::WasmLifecycleAction::Drain;
    } else if (request.kind == nvlink::wasm::kWasmLifecycleReleaseKind) {
        wasm_req.action = nvlink::wasm::WasmLifecycleAction::Release;
    } else if (request.kind == nvlink::wasm::kWasmLifecycleQueryKind) {
        wasm_req.action = nvlink::wasm::WasmLifecycleAction::Query;
    }

    const nvlink::wasm::WasmLifecycleResponse wasm_resp = wasm_manager_->handle_lifecycle(wasm_req);

    std::string encode_error;
    std::vector<uint8_t> encoded_resp;
    if (!nvlink::wasm::encode_wasm_lifecycle_response(wasm_resp, &encoded_resp, &encode_error, limits)) {
        response.status = TaskStatus::Error;
        response.error = "failed to encode WASM lifecycle response: " + encode_error;
        return response;
    }

    switch (wasm_resp.status) {
        case nvlink::wasm::WasmLifecycleStatus::Ok:
            response.status = TaskStatus::Ok;
            break;
        case nvlink::wasm::WasmLifecycleStatus::Rejected:
        case nvlink::wasm::WasmLifecycleStatus::NotFound:
        case nvlink::wasm::WasmLifecycleStatus::Busy:
            response.status = TaskStatus::Rejected;
            break;
        default:
            response.status = TaskStatus::Error;
            break;
    }

    response.selected_gpu = wasm_resp.assigned_gpu;
    response.result = std::move(encoded_resp);
    response.error = wasm_resp.error;
    return response;
}

std::shared_ptr<nvlink::wasm::WasmSandboxManager> BrokerService::wasm_manager() const noexcept {
    return wasm_manager_;
}

int BrokerService::get_or_assign_client_id(const std::string& source) {
    std::lock_guard<std::mutex> lock(client_mutex_);
    const auto it = source_to_client_.find(source);
    if (it != source_to_client_.end()) {
        client_lru_.splice(client_lru_.begin(), client_lru_, it->second);
        return it->second->second;
    }

    if (source_to_client_.size() >= kMaxTrackedSources && !client_lru_.empty()) {
        const auto evicted = client_lru_.back();
        source_to_client_.erase(evicted.first);
        active_client_ids_.erase(evicted.second);
        client_lru_.pop_back();
        if (placer_ != nullptr) {
            placer_->release_client(evicted.second);
        }
    }

    // IDs stay positive and are not reused while an LRU entry still owns them.
    int client_id = next_client_id_.load(std::memory_order_relaxed);
    for (;;) {
        const int next_id = client_id >= INT_MAX ? 1 : client_id + 1;
        next_client_id_.store(next_id, std::memory_order_relaxed);
        if (client_id > 0 && active_client_ids_.find(client_id) == active_client_ids_.end()) break;
        client_id = next_id;
    }

    active_client_ids_.insert(client_id);
    client_lru_.emplace_front(source, client_id);
    source_to_client_.emplace(source, client_lru_.begin());
    if (placer_ != nullptr) {
        placer_->assign_home(client_id);
    }
    return client_id;
}

} // namespace nvlink::broker
