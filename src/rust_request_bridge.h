// SPDX-License-Identifier: MIT
#pragma once

#include "broker_protocol.h"
#include "overhauled_core.h"
#include <utility>

namespace nvlink::broker::rust_core {

inline std::string string_from(OhCoreSpan span) {
    if (span.len == 0) return {};
    return {reinterpret_cast<const char*>(span.data), span.len};
}

inline bool decode(uint8_t version, const std::vector<uint8_t>& body,
                   BrokerRequest& out, uint64_t& request_id, const ProtocolLimits& limits) {
    OhCoreRequestView view{};
    if (overhauled_core_decode_request_v1(version, body.data(), body.size(),
            limits.max_frame_bytes, limits.max_payload_bytes, limits.max_string_bytes, &view) != 0)
        return false;
    BrokerRequest req;
    req.task_id = string_from(view.task_id);
    req.source = string_from(view.source);
    req.destination = string_from(view.destination);
    req.kind = string_from(view.kind);
    req.priority = view.priority;
    req.timeout_ms = view.timeout_ms;
    if (view.payload.len != 0)
        req.payload.assign(view.payload.data, view.payload.data + view.payload.len);
    if (view.present & OH_CORE_DEVICE)
        req.device_preference = string_from(view.device_preference);
    if (view.present & OH_CORE_WORKER) {
        req.worker_class = static_cast<WorkerClass>(view.worker_class);
        req.worker_class_explicit = true;
    }
    if (view.present & OH_CORE_AFFINITY) req.spatial_affinity_key = view.spatial_affinity_key;
    if (view.present & OH_CORE_NUMA) req.preferred_numa_node = view.preferred_numa_node;
    if (view.present & OH_CORE_DEADLINE) req.deadline_unix_ns = view.deadline_unix_ns;
    if (view.present & OH_CORE_PLACEMENT) {
        PlacementIntent p;
        p.mode = static_cast<PlacementMode>(view.placement_mode);
        p.max_bytes = view.placement_max_bytes;
        if (view.present & OH_CORE_PLACEMENT_NODE) p.numa_node = view.placement_numa_node;
        req.locality_placement = p;
    }
    out = std::move(req);
    request_id = view.request_id;
    return true;
}

} // namespace nvlink::broker::rust_core
