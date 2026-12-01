# RFC-001: Overhauled execution-tier integration

This document implements the Overhauled side of the Rakshas WASM-native operating-environment proposal. YuKKi-OS remains the policy/control-plane owner; Overhauled remains the bounded broker, local scheduler and backend-selection owner.

## Responsibilities

- Validate execution requests against a versioned, pinned component profile.
- Verify artifact digest and deployment authorization before staging.
- Select only enabled and compatible execution backends.
- Enforce broker admission, queue, worker, memory, fuel, deadline and output limits.
- Report the actual backend and execution outcome in a receipt.
- Preserve BRK1/BRK2 framing and existing WSM1/NXR1/MED1 semantics.

## Runtime profiles

The integration must distinguish core modules (including legacy WASI Preview 1) from Component Model components. WASI 0.2 is the conservative component profile. WASI 0.3 async functions, streams and futures require an explicitly pinned Wasmtime/toolchain/WIT set and a runtime capability advertisement. Never infer support from a generic WASM flag.

Wasmtime embedding is optional and build-gated. CPU-only broker builds must remain supported without Wasmtime or accelerator SDKs.

## Request lifecycle

1. **Inspect:** parse bounded manifest and reject unsupported profile, WIT lock or resource request.
2. **Authorize:** verify artifact digest, signature, publisher/audience, expiry and replay state. Transport mTLS identity is not a substitute for artifact authorization.
3. **Prepare:** reserve bounded queue/resource permits and stage the verified artifact.
4. **Select:** choose an enabled runtime/backend satisfying policy; record the actual selection.
5. **Activate:** instantiate under host-enforced limits and cancellation supervision.
6. **Receipt:** return state, artifact digest, selected backend, byte counts, elapsed time and stable error code.
7. **Release:** release permits, handles and staged data on every terminal path.

## Required invariants

- No ambient guest access by default.
- No unlimited fuel, memory, queue, concurrency or output setting.
- No partial admission on failed validation.
- Cancellation and timeout release all permits and host resources.
- A requested accelerator is only a hint; report the actual backend.
- Remote delegation is not performed by the broker without an authenticated control-plane decision.
- Existing native broker operations are not forced through WASM.

## Stage gates

1. Shared WIT/manifest fixtures and version negotiation.
2. Runtime-selection abstraction and compile/instantiate boundary.
3. Capability enforcement, signed artifact authorization and lifecycle receipts.
4. NUMA/backend-aware placement and remote-eligibility reporting.
5. Bounded stream adapters and crawler transform integration.
6. Verified cache, package deployment and rollback.
7. Cross-repository conformance, adversarial resource tests and performance validation.

Every stage must pass CPU-only build/test coverage. Accelerator tests remain opt-in and must not gate ordinary CPU-only contributors on unavailable hardware.
