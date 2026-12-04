// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#include "broker_service.h"
#include "geospatial_frame.h"
#include "media_stream.h"
#include "wasm_sandbox.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

namespace nvlink::broker {
struct BrokerServiceTestAccess {
    static int assign(BrokerService& service, const std::string& source) {
        return service.get_or_assign_client_id(source);
    }
    static bool contains(const BrokerService& service, const std::string& source) {
        std::lock_guard<std::mutex> lock(service.client_mutex_);
        return service.source_to_client_.find(source) != service.source_to_client_.end();
    }
    static std::size_t size(const BrokerService& service) {
        std::lock_guard<std::mutex> lock(service.client_mutex_);
        return service.source_to_client_.size();
    }
    static bool numa_arena_created(const BrokerService& service) {
        return service.numa_payload_arena_ != nullptr;
    }
};
} // namespace nvlink::broker

namespace {

std::vector<uint8_t> pack_doubles(const std::array<double, 3>& values) {
    std::vector<uint8_t> payload(values.size() * sizeof(double));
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

std::array<double, 3> unpack_three_doubles(const std::vector<uint8_t>& payload) {
    std::array<double, 3> out{};
    assert(payload.size() == out.size() * sizeof(double));
    for (std::size_t i = 0; i < out.size(); ++i) {
        uint64_t bits = 0;
        for (std::size_t byte = 0; byte < sizeof(double); ++byte) {
            bits = (bits << 8) | payload[i * sizeof(double) + byte];
        }
        std::memcpy(&out[i], &bits, sizeof(bits));
    }
    return out;
}

} // namespace

void test_source_lru_eviction() {
    using namespace nvlink::broker;
    BrokerServiceConfig config;
    config.synthetic_gpu_count = 1;
    BrokerService service(config);

    const int first_id = BrokerServiceTestAccess::assign(service, "source-0");
    for (std::size_t i = 1; i < 16384; ++i) {
        BrokerServiceTestAccess::assign(service, "source-" + std::to_string(i));
    }
    assert(BrokerServiceTestAccess::size(service) == 16384);

    // Touch source-0 to promote it; source-1 must become the least-recently used.
    assert(BrokerServiceTestAccess::assign(service, "source-0") == first_id);
    BrokerServiceTestAccess::assign(service, "source-over-capacity");
    assert(BrokerServiceTestAccess::size(service) == 16384);
    assert(BrokerServiceTestAccess::contains(service, "source-0"));
    assert(!BrokerServiceTestAccess::contains(service, "source-1"));
    assert(BrokerServiceTestAccess::contains(service, "source-over-capacity"));
}

int main() {
    using namespace nvlink::broker;
    test_source_lru_eviction();

    BrokerServiceConfig config;
    config.force_cpu_fallback = true;
    config.protocol_limits.max_payload_bytes = 512U * 1024U;
    BrokerService service(config);

    assert(!service.has_gpu_topology());
    assert(service.gpu_count() == 0);
    assert(!BrokerServiceTestAccess::numa_arena_created(service));

    // A WASM task with a locality preference remains explicitly unsupported
    // and must not even construct the generic compute arena. This protects
    // Wasmtime compile/composition/instantiation from NUMA allocator work.
    BrokerRequest wasm_placement_probe;
    wasm_placement_probe.task_id = "wasm-placement-probe";
    wasm_placement_probe.source = "yukki";
    wasm_placement_probe.destination = "overhauled";
    wasm_placement_probe.kind = nvlink::wasm::kWasmTaskKind;
    wasm_placement_probe.timeout_ms = 3000;
    wasm_placement_probe.payload = {0x01};
    wasm_placement_probe.locality_placement = PlacementIntent{
        PlacementMode::Prefer, 0U, 1U};
    const BrokerResponse wasm_probe_result = service.handle_request(wasm_placement_probe);
    assert(wasm_probe_result.locality_placement_result.has_value());
    assert(wasm_probe_result.locality_placement_result->outcome == PlacementOutcome::Fallback);
    assert(wasm_probe_result.locality_placement_result->reason == PlacementReason::UnsupportedScope);
    assert(!BrokerServiceTestAccess::numa_arena_created(service));

    BrokerRequest req;
    req.task_id = "task-abc";
    req.source = "yukki";
    req.destination = "overhauled";
    req.kind = "inference";
    req.priority = 5;
    req.timeout_ms = 3000;
    req.payload = pack_doubles({1.0, 2.0, 3.0});
    assert((req.payload == std::vector<uint8_t>{
                               0x3F, 0xF0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                               0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                               0x40, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}));

    BrokerResponse ok = service.handle_request(req);
    assert(ok.status == TaskStatus::Ok);
    assert(ok.selected_gpu == -1);
    const auto output = unpack_three_doubles(ok.result);
    assert(output[0] == 2.0);
    assert(output[1] == 4.0);
    assert(output[2] == 6.0);

    // Requests without a directive retain the original path and do not emit
    // a synthetic placement result.
    assert(!ok.locality_placement_result.has_value());

    BrokerRequest prefer_placement = req;
    prefer_placement.task_id = "task-prefer-placement";
    prefer_placement.locality_placement = PlacementIntent{
        PlacementMode::Prefer, 0U, static_cast<uint64_t>(req.payload.size())};
    const BrokerResponse prefer_result = service.handle_request(prefer_placement);
    assert(prefer_result.status == TaskStatus::Ok);
    assert(prefer_result.locality_placement_result.has_value());
    if (prefer_result.locality_placement_result->outcome == PlacementOutcome::Honored) {
        assert(prefer_result.locality_placement_result->applied_numa_node == 0U);
        assert(!prefer_result.locality_placement_result->reason.has_value());
    } else {
        assert(prefer_result.locality_placement_result->outcome == PlacementOutcome::Fallback);
        assert(prefer_result.locality_placement_result->reason.has_value());
        assert(!prefer_result.locality_placement_result->applied_numa_node);
    }

    BrokerRequest bound_placement = req;
    bound_placement.task_id = "task-bound-placement";
    bound_placement.locality_placement = PlacementIntent{
        PlacementMode::Bind, 0U, static_cast<uint64_t>(req.payload.size())};
    const BrokerResponse bound_result = service.handle_request(bound_placement);
    assert(bound_result.locality_placement_result.has_value());
    if (bound_result.locality_placement_result->outcome == PlacementOutcome::Honored) {
        assert(bound_result.status == TaskStatus::Ok);
        assert(bound_result.locality_placement_result->applied_numa_node == 0U);
        assert(!bound_result.locality_placement_result->reason.has_value());
    } else {
        assert(bound_result.status == TaskStatus::Rejected);
        assert(bound_result.locality_placement_result->outcome == PlacementOutcome::Rejected);
        assert(bound_result.locality_placement_result->reason.has_value());
        assert(!bound_result.locality_placement_result->applied_numa_node);
    }

    BrokerRequest interleave_placement = req;
    interleave_placement.task_id = "task-interleave-placement";
    interleave_placement.payload.assign(256U * 1024U, 0U);
    interleave_placement.locality_placement = PlacementIntent{
        PlacementMode::Interleave, std::nullopt,
        static_cast<uint64_t>(interleave_placement.payload.size())};
    const BrokerResponse interleave_result = service.handle_request(interleave_placement);
    assert(interleave_result.locality_placement_result.has_value());
    if (interleave_result.locality_placement_result->outcome == PlacementOutcome::Honored) {
        assert(interleave_result.status == TaskStatus::Ok);
        assert(!interleave_result.locality_placement_result->applied_numa_node);
        assert(!interleave_result.locality_placement_result->reason.has_value());
    } else {
        assert(interleave_result.status == TaskStatus::Rejected);
        assert(interleave_result.locality_placement_result->outcome == PlacementOutcome::Rejected);
        assert(interleave_result.locality_placement_result->reason.has_value());
    }

    // BrokerService also validates in-process placement intents rather than
    // trusting that every caller arrived through the BRK2 decoder.
    BrokerRequest partial_prefer = req;
    partial_prefer.locality_placement = PlacementIntent{
        PlacementMode::Prefer, 0U, static_cast<uint64_t>(req.payload.size() - 1U)};
    const BrokerResponse partial_prefer_result = service.handle_request(partial_prefer);
    assert(partial_prefer_result.status == TaskStatus::Ok);
    assert(partial_prefer_result.locality_placement_result.has_value());
    assert(partial_prefer_result.locality_placement_result->outcome == PlacementOutcome::Fallback);
    assert(partial_prefer_result.locality_placement_result->reason == PlacementReason::SizeLimit);

    BrokerRequest partial_bind = req;
    partial_bind.locality_placement = PlacementIntent{
        PlacementMode::Bind, 0U, static_cast<uint64_t>(req.payload.size() - 1U)};
    const BrokerResponse partial_bind_result = service.handle_request(partial_bind);
    assert(partial_bind_result.status == TaskStatus::Rejected);
    assert(partial_bind_result.locality_placement_result.has_value());
    assert(partial_bind_result.locality_placement_result->outcome == PlacementOutcome::Rejected);
    assert(partial_bind_result.locality_placement_result->reason == PlacementReason::SizeLimit);

    BrokerRequest invalid_mode = req;
    invalid_mode.locality_placement = PlacementIntent{
        static_cast<PlacementMode>(99), 0U, static_cast<uint64_t>(req.payload.size())};
    const BrokerResponse invalid_mode_result = service.handle_request(invalid_mode);
    assert(invalid_mode_result.status == TaskStatus::Rejected);
    assert(invalid_mode_result.error == "invalid locality placement mode");

    BrokerRequest invalid_interleave = req;
    invalid_interleave.locality_placement = PlacementIntent{
        PlacementMode::Interleave, 0U, static_cast<uint64_t>(req.payload.size())};
    const BrokerResponse invalid_interleave_result = service.handle_request(invalid_interleave);
    assert(invalid_interleave_result.status == TaskStatus::Rejected);
    assert(invalid_interleave_result.error ==
           "interleave locality placement must not specify a NUMA node");

    BrokerRequest invalid_timeout_req = req;
    invalid_timeout_req.timeout_ms = 0;
    BrokerResponse zero_timeout = service.handle_request(invalid_timeout_req);
    assert(zero_timeout.status == TaskStatus::Rejected);
    assert(zero_timeout.error == "timeout_ms must be greater than zero");

    invalid_timeout_req.timeout_ms = BROKER_MAX_TIMEOUT_MS + 1;
    BrokerResponse oversized_timeout = service.handle_request(invalid_timeout_req);
    assert(oversized_timeout.status == TaskStatus::Rejected);
    assert(oversized_timeout.error == "timeout_ms exceeds maximum of 300000 ms");

    req.payload = {0x01, 0x02, 0x03};
    BrokerResponse bad = service.handle_request(req);
    assert(bad.status == TaskStatus::Error);
    assert(!bad.error.empty());

    {
        BrokerServiceConfig timeout_config;
        timeout_config.force_cpu_fallback = true;
        timeout_config.simulated_latency_ms = 100;
        BrokerService timeout_service(timeout_config);
        BrokerRequest timeout_req = req;
        timeout_req.timeout_ms = 10;
        timeout_req.payload = pack_doubles({1.0, 2.0, 3.0});
        const BrokerResponse timed_out = timeout_service.handle_request(timeout_req);
        assert(timed_out.status == TaskStatus::Timeout);
        assert(timed_out.result.empty());
        assert(timed_out.error == "request timed out");
    }

    // geospatial.frame.v1 kind: a well-formed NXR1 payload round trips as Ok.
    {
        nvlink::geospatial::GeospatialFrame frame;
        frame.latitude = 10.0;
        frame.longitude = 20.0;
        frame.altitude = 30.0;
        frame.velocity_x = 1.0;
        frame.velocity_y = 2.0;
        frame.velocity_z = 3.0;
        frame.fluidity = 0.5;
        frame.drag = 0.25;
        frame.divergence = 0.125;
        frame.payload = {0xAA, 0xBB};

        std::vector<uint8_t> encoded;
        std::string error;
        const bool encode_ok = nvlink::geospatial::encode_nxr1_frame(frame, &encoded, &error);
        assert(encode_ok);

        BrokerRequest geo_req;
        geo_req.task_id = "task-geo";
        geo_req.source = "yukki";
        geo_req.destination = "overhauled";
        geo_req.kind = nvlink::geospatial::kGeospatialFrameKind;
        geo_req.priority = 1;
        geo_req.timeout_ms = 3000;
        geo_req.payload = encoded;

        BrokerResponse geo_ok = service.handle_request(geo_req);
        assert(geo_ok.status == TaskStatus::Ok);
        assert(geo_ok.error.empty());

        nvlink::geospatial::GeospatialFrame decoded;
        const bool decode_ok = nvlink::geospatial::decode_nxr1_frame(geo_ok.result, &decoded, &error);
        assert(decode_ok);
        assert(decoded.latitude == frame.latitude);
        assert(decoded.payload == frame.payload);

        // Typed NXR1 consumers still read their protocol vector. They must
        // report unsupported_scope rather than claiming the unused arena copy
        // was honored.
        BrokerRequest geo_prefer = geo_req;
        geo_prefer.locality_placement = PlacementIntent{
            PlacementMode::Prefer, 0U, static_cast<uint64_t>(geo_prefer.payload.size())};
        const BrokerResponse geo_prefer_response = service.handle_request(geo_prefer);
        assert(geo_prefer_response.status == TaskStatus::Ok);
        assert(geo_prefer_response.locality_placement_result.has_value());
        assert(geo_prefer_response.locality_placement_result->outcome == PlacementOutcome::Fallback);
        assert(geo_prefer_response.locality_placement_result->reason ==
               PlacementReason::UnsupportedScope);

        BrokerRequest geo_bind = geo_req;
        geo_bind.locality_placement = PlacementIntent{
            PlacementMode::Bind, 0U, static_cast<uint64_t>(geo_bind.payload.size())};
        const BrokerResponse geo_bind_response = service.handle_request(geo_bind);
        assert(geo_bind_response.status == TaskStatus::Rejected);
        assert(geo_bind_response.locality_placement_result.has_value());
        assert(geo_bind_response.locality_placement_result->outcome == PlacementOutcome::Rejected);
        assert(geo_bind_response.locality_placement_result->reason ==
               PlacementReason::UnsupportedScope);

        // A malformed NXR1 payload (bad magic) must be rejected, not crash
        // or silently fall through to the double-array compute path.
        BrokerRequest geo_bad = geo_req;
        geo_bad.payload = encoded;
        geo_bad.payload[0] ^= 0xFF;
        BrokerResponse geo_rejected = service.handle_request(geo_bad);
        assert(geo_rejected.status == TaskStatus::Rejected);
        assert(!geo_rejected.error.empty());
    }

    {
        nvlink::media::MediaStreamFrame frame;
        frame.media_type = nvlink::media::MediaType::Video;
        frame.codec = "h264";
        frame.stream_id = "camera-1";
        frame.sequence_number = 7;
        frame.timestamp_ns = 1234;
        frame.width = 640;
        frame.height = 480;
        frame.is_keyframe = true;
        frame.payload = {0x01, 0x02, 0x03};

        std::vector<uint8_t> encoded;
        std::string error;
        const bool encode_ok = nvlink::media::encode_media_stream_frame(frame, &encoded, &error);
        assert(encode_ok);

        BrokerRequest media_req;
        media_req.task_id = "task-media";
        media_req.source = "yukki";
        media_req.destination = "overhauled";
        media_req.kind = nvlink::media::kMediaStreamKind;
        media_req.priority = 1;
        media_req.timeout_ms = 3000;
        media_req.payload = encoded;

        const BrokerResponse media_ok = service.handle_request(media_req);
        assert(media_ok.status == TaskStatus::Ok);
        assert(media_ok.error.empty());
        nvlink::media::MediaStreamFrame decoded;
        const bool decode_ok = nvlink::media::decode_media_stream_frame(
            media_ok.result, &decoded, &error);
        assert(decode_ok);
        assert(decoded.stream_id == frame.stream_id);
        assert(decoded.sequence_number == frame.sequence_number);
        assert(decoded.payload == frame.payload);

        BrokerRequest media_bad = media_req;
        media_bad.payload[0] ^= 0xFF;
        const BrokerResponse media_rejected = service.handle_request(media_bad);
        assert(media_rejected.status == TaskStatus::Rejected);
        assert(!media_rejected.error.empty());
    }

    // YuKKi's exact-CPU class overrides a GPU preference; throughput
    // classification can still use GPU when the broker's local policy allows it.
    {
        BrokerServiceConfig class_config;
        class_config.synthetic_gpu_count = 1;
        class_config.default_backend = BackendKind::Gpu;
        class_config.gpu_offload_threshold_bytes = 1;
        BrokerService class_service(class_config);

        BrokerRequest exact = req;
        exact.task_id = "worker-exact-cpu";
        exact.payload = pack_doubles({1.0, 2.0, 3.0});
        exact.worker_class = WorkerClass::ExactCpu;
        exact.worker_class_explicit = true;
        exact.device_preference = "gpu";
        const BrokerResponse exact_response = class_service.handle_request(exact);
        assert(exact_response.status == TaskStatus::Ok);
        assert(exact_response.backend == BackendKind::Cpu);
        assert(exact_response.selected_gpu == -1);

        BrokerRequest throughput = exact;
        throughput.task_id = "worker-throughput";
        throughput.worker_class = WorkerClass::Throughput;
        throughput.device_preference.clear();
        const BrokerResponse throughput_response = class_service.handle_request(throughput);
        assert(throughput_response.status == TaskStatus::Ok);
        assert(throughput_response.backend == BackendKind::Gpu);
        assert(throughput_response.selected_gpu == 0);
    }

    std::cout << "broker_service_test passed\n";
    return 0;
}
