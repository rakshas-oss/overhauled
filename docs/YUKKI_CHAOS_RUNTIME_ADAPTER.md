# YuKKi-OS Conditional Chaos Runtime Adapter

**Status:** Additive Overhauled adapter library. It emits advisory execution
observations; it does not implement YuKKi-OS pruning, eligibility, permutation,
or scheduling.

## Boundary

YuKKi-OS owns hard eligibility, conditional pruning, defer/retry policy,
permutation budgets, Chaos state, and final admission. Overhauled owns local
execution and reports what actually happened. The adapter is deliberately
one-way: it cannot make an ineligible candidate eligible or select/dispatch a
candidate.

The public API is
`chaos_runtime_observation_adapter.h`, exported as the
`Overhauled::chaos_runtime_observation_adapter` CMake target.

## Backend adapters

The adapter set normalizes actual broker response backend identities for
CPU, GPU, and NPU. It reads `BrokerResponse::backend`, not the requested
device preference. A CPU fallback is labelled `fallback`; failed, timed-out,
and rejected responses are not labelled completed.

Capabilities and normalized costs are caller-supplied. The adapter refuses
non-finite or out-of-range costs instead of inventing a normalization window
or assuming a device has a capability. Production use must define and version
the measurement window and method before comparing costs across backend types.

## Placement evidence

- Worker NUMA node is emitted only when worker telemetry is available and
  reports a node; evidence is `worker_affinity_applied`.
- An allocator-honored payload placement without worker-affinity evidence is
  represented as `page_residency_verified` with a null NUMA node.
- Otherwise placement is `unknown`.

Page placement is never promoted to worker affinity. This preserves the v1
contract's rule that a NUMA hint requires verified worker-affinity evidence.

## Conditional pruning integration

YuKKi-OS may consume completed observations as telemetry for its own candidate
evaluation. The adapter does not export Overhauled queue internals as a hard
eligibility verdict, does not classify a preference mismatch as rejection,
and does not execute the ELSE/WHILE recovery loop. YuKKi-OS must revalidate
capacity, deadline, topology, security policy and atomic admission immediately
before dispatch. Missing/stale observations remain unknown/deferred rather
than becoming hard rejects.

WASM runtime composition remains a separate execution lane. Do not treat a
default broker backend field on a WASM lifecycle/task response as proof that
the WASM work ran on a CPU/GPU/NPU compute backend; only call this generic
compute observation adapter where the response backend has execution meaning.
No Wasmtime/WasmEdge lifecycle, BRK1/BRK2, WSM1, NXR1, or media protocol is
changed.

## Build and test

The adapter target has no vendor SDK, mandatory runtime, or new wire dependency.
The focused test exercises CPU/GPU/NPU identity, completed/fallback/failed/
rejected outcomes, verified worker placement versus page residency, invalid
cost rejection, and schema-shaped JSON serialization. Physical accelerator
qualification remains separate from CPU-only conformance.
