// SPDX-License-Identifier: MIT
#include "chaos_runtime_observation_adapter.h"

#include <cassert>
#include <cmath>
#include <string>

using namespace nvlink::broker;
using namespace nvlink::chaos;

int main() {
    const NormalizedCosts costs{0.2, 0.3, 0.4};
    const RuntimeCapabilities caps{true, true};

    for (const auto backend : {BackendKind::Cpu, BackendKind::Gpu, BackendKind::Npu}) {
        BrokerResponse response;
        response.status = TaskStatus::Ok;
        response.backend = backend;
        const auto adapted = make_runtime_observation(42, response, caps, costs);
        assert(adapted);
        assert(adapted.observation.backend == backend);
        assert(adapted.observation.outcome == ObservationOutcome::Completed);
        std::string json;
        assert(serialize_runtime_observation(adapted.observation, &json));
        assert(json.find("\"candidate_id\":42") != std::string::npos);
        assert(json.find("\"outcome\":\"completed\"") != std::string::npos);
    }

    BrokerResponse fallback;
    fallback.status = TaskStatus::Ok;
    fallback.backend = BackendKind::Cpu;
    fallback.fell_back_to_cpu = true;
    auto adapted = make_runtime_observation(7, fallback, {}, costs);
    assert(adapted && adapted.observation.outcome == ObservationOutcome::Fallback);

    BrokerResponse rejected;
    rejected.status = TaskStatus::Rejected;
    adapted = make_runtime_observation(8, rejected, {}, costs);
    assert(adapted && adapted.observation.outcome == ObservationOutcome::Rejected);

    BrokerResponse failed;
    failed.status = TaskStatus::Timeout;
    adapted = make_runtime_observation(9, failed, {}, costs);
    assert(adapted && adapted.observation.outcome == ObservationOutcome::Failed);

    BrokerResponse placed;
    placed.status = TaskStatus::Ok;
    placed.worker_telemetry_available = true;
    placed.worker_numa_node = 3;
    adapted = make_runtime_observation(10, placed, {}, costs);
    assert(adapted && adapted.observation.numa_node == 3);
    assert(adapted.observation.placement_evidence == "worker_affinity_applied");

    BrokerResponse page_only;
    page_only.status = TaskStatus::Ok;
    page_only.locality_placement_result = PlacementResult{
        PlacementOutcome::Honored, 3U, std::nullopt};
    adapted = make_runtime_observation(11, page_only, {}, costs);
    assert(adapted && !adapted.observation.numa_node.has_value());
    assert(adapted.observation.placement_evidence == "page_residency_verified");

    auto invalid_costs = make_runtime_observation(12, page_only, {}, {0.1, NAN, 0.3});
    assert(!invalid_costs && invalid_costs.error == AdapterError::InvalidCosts);

    RuntimeObservation malformed;
    malformed.numa_node = 2;
    malformed.placement_evidence = "page_residency_verified";
    std::string json = "stale";
    assert(!serialize_runtime_observation(malformed, &json));
    assert(json.empty());
    return 0;
}
