# Chaos runtime observation contract v1

**Status:** Shared v1 contract, YuKKi-OS parser foundation, and additive Overhauled
CPU/GPU/NPU execution-observation adapter. This does not claim a production
benchmark emitter or live scheduler integration is wired.

## Ownership

Overhauled reports facts about an execution attempt it performed. YuKKi-OS
retains workload meaning, policy, hard candidate eligibility, and Chaos
scheduling semantics. An observation cannot grant eligibility or override a
scheduler constraint.

The JSON Schema is
[`protocol/chaos-runtime-observation-v1.schema.json`](../protocol/chaos-runtime-observation-v1.schema.json).
The canonical compatibility sample is
[`tests/fixtures/interop/chaos-runtime-observation-v1.json`](../tests/fixtures/interop/chaos-runtime-observation-v1.json).

## Required evidence

- `backend` is the backend actually used, never the requested backend.
- `outcome` distinguishes completed execution from failure, fallback and
  rejection. Only completed observations may enter heuristic ranking.
- `capabilities` describes the selected candidate's supported workload
  characteristics; it is not a promise of current free capacity.
- `placement.evidence` distinguishes worker affinity, page residency,
  residency-only evidence and unknown placement. A NUMA node is valid only
  with `worker_affinity_applied`.
- `costs` are finite normalized values in [0, 1], lower is better. The
  producer must document its normalization window and sampling method before
  these values are used for production scheduling.

## Safety and interpretation

1. YuKKi-OS computes `eligible` independently after its own capacity,
   sandbox, deadline, affinity, policy and backend checks. It must not accept
   eligibility from this document.
2. Missing or unverified NUMA evidence maps to no NUMA hint. Page residency
   does not prove worker affinity; residency-only telemetry does not prove
   physical locality.
3. The backend field records observed execution. A request for GPU/NPU is not
   proof of selection. Fallback and rejected attempts are not ranking samples.
4. No automatic CPU/GPU/NPU threshold is defined here. Cross-backend cost
   comparisons require a workload-specific measurement protocol.
5. This contract is advisory telemetry, not a wire-protocol change. It does
   not alter BRK1, BRK2, WSM1, NXR1, or any existing broker message.

## Conformance

Both repositories carry the same fixture. YuKKi-OS validates the version,
bounds, outcome, costs and placement evidence before converting an observation
into a `ChaosPlacementCandidate`. The caller supplies eligibility separately.
Future Overhauled emitters must validate their output against the JSON Schema
and the same fixture before the paired benchmark consumes it.

## Example

```json
{
  "schema": "chaos-runtime-observation/v1",
  "candidate_id": 17,
  "outcome": "completed",
  "backend": "gpu",
  "capabilities": {
    "memory_bandwidth": true,
    "parallel": true
  },
  "placement": {
    "numa_node": 2,
    "evidence": "worker_affinity_applied"
  },
  "costs": {
    "baseline": 0.2,
    "latency": 0.3,
    "throughput": 0.4
  }
}
```
