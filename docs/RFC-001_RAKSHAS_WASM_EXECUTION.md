# RFC-001: Overhauled execution service interoperability

Overhauled provides the WASM execution service used optionally by YuKKi-OS. This RFC defines the cross-repository boundary; it does not redefine YuKKi-OS as a WASM operating system.

## Responsibility boundary

Overhauled owns:
- WASM runtime integration, component validation and runtime compatibility.
- Component composition and execution lifecycle.
- Artifact staging, integrity and deployment authorization.
- Host-enforced resource quotas and capability mediation.
- Runtime/backend selection, execution receipts and telemetry.
- Bounded execution queues and optional accelerator dispatch.

YuKKi-OS owns native OS functionality, workload intent, NUMA-aware native scheduling, node identity, mesh policy and the decision whether to delegate a workload. It uses a narrow client/adapter; it does not embed a second general-purpose WASM runtime manager.

## Interoperability contract

The versioned request/receipt boundary includes request, deployment and release IDs; artifact digest and profile; bounded resource requirements; a host-resolved capability profile; placement hints; lifecycle/cancellation; actual backend and outcome.

A requested accelerator or remote-placement preference is advisory. The receipt must report actual runtime/backend selection. Unknown contract versions, unknown fields where strict decoding is required, invalid limits, unsupported component profiles and malformed digests are rejected before staging.

## Security

- mTLS authenticates the transport peer; it is not artifact authorization.
- Verify artifact digest and publisher signature, audience, expiry and replay state before activation.
- Resolve capability-set identifiers against trusted host policy; never interpret guest-declared capability strings as grants.
- Enforce memory, fuel/instruction, wall-clock, instance, input/output and queue limits in the host.
- Cancellation and every terminal failure path release all permits and staged resources.
- Untrusted crawler content is data only and cannot authorize deployment.

## Runtime compatibility

Keep legacy core-module/WASI Preview 1 support separate from Component Model execution. Pin the Component Model/WIT and WASI profile to the actual supported runtime build. Do not advertise WASI 0.3 async/streams merely because the manifest has a profile enum; enable it only after the selected Wasmtime release, WIT package lock and conformance tests are pinned together.

## Staged delivery

1. Canonical manifest, strict validation and shared golden fixtures.
2. Runtime-selection and lifecycle adapter using existing Overhauled sandbox/composition foundations.
3. Artifact authorization, capability mediation, quotas and receipts.
4. Backend eligibility and actual placement reporting.
5. Bounded stream transformation for opt-in crawler workloads.
6. Verified artifact cache, package deployment, rollout and rollback.
7. Cross-repository adversarial, compatibility and performance qualification.

## Compatibility constraints

Preserve existing native broker operations and BRK1/BRK2, NXR1, WSM1 and MED1 contracts. CPU-only builds remain supported. Hardware-specific backends are optional and report actual selection. Do not weaken existing tests or require unavailable accelerator hardware for ordinary CI.

## Non-goals

- Owning YuKKi-OS kernel or system-service architecture.
- Requiring YuKKi-OS to host Wasmtime.
- Replacing native execution with WASM.
- Automatically executing crawled content.
- Treating transport authentication as code-signing authorization.
