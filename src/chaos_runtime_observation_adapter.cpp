// SPDX-License-Identifier: MIT
#include "chaos_runtime_observation_adapter.h"

#include <cmath>
#include <iomanip>
#include <sstream>

namespace nvlink::chaos {
namespace {

bool valid_cost(double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

const char* outcome_name(ObservationOutcome outcome) noexcept {
    switch (outcome) {
        case ObservationOutcome::Completed: return "completed";
        case ObservationOutcome::Failed: return "failed";
        case ObservationOutcome::Fallback: return "fallback";
        case ObservationOutcome::Rejected: return "rejected";
    }
    return "failed";
}

bool valid_evidence(const std::string& evidence) noexcept {
    return evidence == "unknown" || evidence == "worker_affinity_applied" ||
           evidence == "page_residency_verified" || evidence == "residency_only";
}

} // namespace

AdapterResult make_runtime_observation(
    uint64_t candidate_id,
    const nvlink::broker::BrokerResponse& response,
    RuntimeCapabilities capabilities,
    NormalizedCosts costs) noexcept {
    AdapterResult result;
    if (!valid_cost(costs.baseline) || !valid_cost(costs.latency) ||
        !valid_cost(costs.throughput)) {
        result.error = AdapterError::InvalidCosts;
        return result;
    }

    RuntimeObservation observation;
    observation.candidate_id = candidate_id;
    observation.backend = response.backend;
    observation.capabilities = capabilities;
    observation.costs = costs;

    if (response.status == nvlink::broker::TaskStatus::Rejected) {
        observation.outcome = ObservationOutcome::Rejected;
    } else if (response.status != nvlink::broker::TaskStatus::Ok) {
        observation.outcome = ObservationOutcome::Failed;
    } else if (response.fell_back_to_cpu) {
        observation.outcome = ObservationOutcome::Fallback;
    } else {
        observation.outcome = ObservationOutcome::Completed;
    }

    // Worker NUMA telemetry is the only evidence that authorizes a NUMA node.
    // Allocator page-placement evidence is represented separately and never
    // promoted into worker-affinity evidence.
    if (response.worker_telemetry_available && response.worker_numa_node.has_value()) {
        observation.numa_node = response.worker_numa_node;
        observation.placement_evidence = "worker_affinity_applied";
    } else if (response.locality_placement_result.has_value() &&
               response.locality_placement_result->outcome ==
                   nvlink::broker::PlacementOutcome::Honored) {
        observation.placement_evidence = "page_residency_verified";
    }

    result.observation = observation;
    return result;
}

bool serialize_runtime_observation(
    const RuntimeObservation& observation,
    std::string* output) noexcept {
    if (output == nullptr) return false;
    output->clear();
    if (!valid_cost(observation.costs.baseline) ||
        !valid_cost(observation.costs.latency) ||
        !valid_cost(observation.costs.throughput) ||
        !valid_evidence(observation.placement_evidence) ||
        (observation.numa_node.has_value() &&
         observation.placement_evidence != "worker_affinity_applied")) {
        return false;
    }

    const char* backend = nvlink::broker::backend_name(observation.backend);
    if (std::string(backend) == "unknown") return false;

    try {
        std::ostringstream stream;
        stream << std::setprecision(17)
               << "{\"schema\":\"chaos-runtime-observation/v1\","
               << "\"candidate_id\":" << observation.candidate_id << ','
               << "\"outcome\":\"" << outcome_name(observation.outcome) << "\","
               << "\"backend\":\"" << backend << "\","
               << "\"capabilities\":{\"memory_bandwidth\":"
               << (observation.capabilities.memory_bandwidth ? "true" : "false")
               << ",\"parallel\":" << (observation.capabilities.parallel ? "true" : "false")
               << "},\"placement\":{\"numa_node\":";
        if (observation.numa_node.has_value()) stream << *observation.numa_node;
        else stream << "null";
        stream << ",\"evidence\":\"" << observation.placement_evidence << "\"},"
               << "\"costs\":{\"baseline\":" << observation.costs.baseline
               << ",\"latency\":" << observation.costs.latency
               << ",\"throughput\":" << observation.costs.throughput << "}}";
        *output = stream.str();
        return true;
    } catch (...) {
        output->clear();
        return false;
    }
}

} // namespace nvlink::chaos
