// SPDX-License-Identifier: MIT
#pragma once

#include "broker_protocol.h"

#include <cstdint>
#include <optional>
#include <string>

namespace nvlink::chaos {

struct NormalizedCosts {
    double baseline = 0.0;
    double latency = 0.0;
    double throughput = 0.0;
};

struct RuntimeCapabilities {
    bool memory_bandwidth = false;
    bool parallel = false;
};

enum class ObservationOutcome : uint8_t { Completed, Failed, Fallback, Rejected };

struct RuntimeObservation {
    uint64_t candidate_id = 0;
    ObservationOutcome outcome = ObservationOutcome::Failed;
    nvlink::broker::BackendKind backend = nvlink::broker::BackendKind::Cpu;
    RuntimeCapabilities capabilities{};
    std::optional<uint32_t> numa_node;
    std::string placement_evidence = "unknown";
    NormalizedCosts costs{};
};

enum class AdapterError : uint8_t {
    None,
    InvalidCosts,
    InvalidPlacementEvidence,
    NumaEvidenceMismatch,
};

struct AdapterResult {
    AdapterError error = AdapterError::None;
    RuntimeObservation observation{};
    explicit operator bool() const noexcept { return error == AdapterError::None; }
};

// Converts broker execution facts into the shared v1 observation contract.
// Costs and capability claims are supplied by the caller; this adapter never
// fabricates normalization or infers capabilities from a requested device.
AdapterResult make_runtime_observation(
    uint64_t candidate_id,
    const nvlink::broker::BrokerResponse& response,
    RuntimeCapabilities capabilities,
    NormalizedCosts costs) noexcept;

// Serialize the validated observation as a compact JSON object matching
// protocol/chaos-runtime-observation-v1.schema.json. Returns false on invalid
// values; output is cleared on failure.
bool serialize_runtime_observation(
    const RuntimeObservation& observation,
    std::string* output) noexcept;

} // namespace nvlink::chaos
