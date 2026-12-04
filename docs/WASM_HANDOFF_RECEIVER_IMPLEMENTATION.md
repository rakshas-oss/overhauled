# WASM handoff receiver

This opt-in library implements the receiver-side application state machine and
cryptographic/artifact verification primitives. It does **not** add a
network-facing BRK2 handler to the ordinary broker listener. Separately,
`ENABLE_WASM_HANDOFF_HTTP` provides the TLS 1.3 mTLS HTTPS ingress described
in [WASM_HANDOFF_MTLS_HTTP.md](WASM_HANDOFF_MTLS_HTTP.md); that ingress is not a
BRK route and does not change BRK1/BRK2/WSM1 framing.

Configure and run the receiver unit test with:

```sh
cmake -S . -B build -DENABLE_WASM_HANDOFF=ON -DENABLE_CUDA=OFF
cmake --build build --target wasm_handoff_receiver_test
ctest --test-dir build --output-on-failure -R wasm_handoff_receiver_test
```

OpenSSL Crypto (1.1.1 or newer) is required only when
`ENABLE_WASM_HANDOFF=ON`. The default broker build and optional
`ENABLE_WASM_RUNTIME` Wasmtime build remain independent.

## Implemented

- Ed25519 sign/verify helpers using OpenSSL EVP, with operator-provisioned
  raw keys and exact issuer/subject/audience trust tuples.
- Canonical JSON construction for prepare, artifact chunk, activation,
  signed prepare decision and signed receipt messages.
- Separate publisher-attestation verification; transport sender trust does
  not confer permission to publish artifacts.
- Bounded message replay guard, global/per-sender message token buckets, and
  global/per-sender ingress-byte token buckets with bounded subject tracking.
- Bounded concurrent prepare sessions, total staged-byte accounting, bounded
  module/chunk lengths, strict increasing chunk offsets and per-chunk/final
  SHA-256 verification.
- Prepare/transfer/activation state handling, configured compile-only module
  validation callback, atomic runtime activation callback, and signed receipt.
- Failed validation/activation discards the new prepared session and leaves
  the receiver's prior active-release record untouched.

## Required deployment configuration

The receiver fails closed unless local policy supplies:

- An authorized sender trust store and a separate publisher trust store.
- A receipt signing key and a receipt audience.
- A Wasmtime module validator that actually compiles/validates each complete
  staged module.
- An activation callback that owns/copies the verified bytes and atomically
  promotes the complete release. A failed callback must not change the
  previously active runtime.

The optional `WasmHandoffRuntimeBridge` is compiled when both
`ENABLE_WASM_RUNTIME=ON` and `ENABLE_WASM_HANDOFF=ON`. It binds the receiver
policy to a real Wasmtime compile-only validator and a runtime activation
callback. The callback builds a fresh `WasmCompositionRuntime`, rechecks every
module digest, compiles/registers the full release in a new Store/Linker, and
swaps the active runtime pointer only after the entire set succeeds. Readers
that already hold the previous runtime shared pointer can finish against it;
new readers observe the promoted release. A failed compile leaves the active
pointer unchanged.

Enable and test the combined runtime path with:

```sh
cmake -S . -B build-wasm \
  -DENABLE_WASM_RUNTIME=ON \
  -DENABLE_WASM_HANDOFF=ON \
  -DWASMTIME_ROOT=/path/to/wasmtime-c-api
cmake --build build-wasm --target wasm_handoff_runtime_bridge_test
ctest --test-dir build-wasm --output-on-failure -R 'wasm_(composition|handoff_runtime_bridge)_test'
```

The receiver currently supports the Wasmtime engine family only. It does not
infer availability from discovery labels or from a remote preferred-backend
hint. The bridge is an in-process activation manager; it does not create
task-level isolation or wire a new network listener into the broker.

## Deliberate integration boundaries

- **Separate transports:** no artifact-handoff handler is added to the ordinary
  BRK1/BRK2 listener. The optional `ENABLE_WASM_HANDOFF_HTTP` adapter exposes
  the dedicated TLS 1.3 mTLS prepare/chunks/activate routes. It binds the client
  certificate fingerprint to a configured tenant and expected sender identity,
  then applies bounded endpoint framing before invoking `HandoffReceiver`.
  Other embedders must provide equivalent authenticated transport, identity
  binding and frame validation before calling the receiver API.
- **Replay journal (optional):** construct `ReplayGuard(capacity, journal_path)`
  to append accepted nonces to a private journal file (0600 on POSIX) and fsync each record before
  returning success. The journal is restored on process restart, is limited to
  64 MiB, and is intended for a single broker process. Do not share one journal
  across concurrent broker processes.
- **Process-local staging and activation:** prepared bytes, session metadata
  and the active receipt map still live in memory. Multi-process or restart-safe
  deployments require shared durable replay storage and durable staging.
- **No tenant sandbox claim:** the currently shared-Store Wasmtime embedding
  is not an untrusted multi-tenant isolation boundary. Run trusted artifacts
  only or isolate the receiver/runtime in a separate process until the
  necessary fuel, interruption, WASI grant and per-task teardown controls are
  implemented and qualified.
- **Streams are not gated by this trust store:** NXR1/MED1 stream ingestion
  remains available to untrusted publishers and is constrained by separate
  frame limits, bounded storage, rate limits, connection quotas and
  backpressure.

The optional mTLS HTTPS handoff endpoint is implemented and documented, but
the standalone Linux `wasm_handoff_httpd` bootstrap has no runtime activation
callback and cannot activate releases. Do not describe that bootstrap as a
complete deployment service or the shared-Store runtime bridge as a general
untrusted-code or hostile multi-tenant sandbox. Qualify the exact embedded
runtime callbacks and process-isolation boundary used by a deployment.


The optional replay journal prevents a previously accepted signed nonce from
being accepted again after a broker process restart, provided the same journal
file is mounted and retained. It does not persist partially transferred module
bytes, prepared sessions, active-release metadata, or runtime state. A clean
restart-safe handoff still requires a transactional staging store and durable
activation state machine. Journal write, sync, or capacity errors fail closed:
`consume` returns false and the caller must not acknowledge acceptance.


## Latency isolation and callback deadlines

The receiver now uses non-blocking activation admission: if another activation
is already validating or promoting a release, a concurrent activation returns
`activation_busy` rather than waiting on the activation mutex.

`HandoffPolicy` requires deadline-aware callbacks by default. The shared
monotonic callback deadline is passed to `module_validator_until` and
`activate_release_until`; the default budget is 30 seconds. The Wasmtime
bridge checks between module compilations and immediately before atomic
runtime publication. Legacy callbacks require an explicit opt-out and do not
provide a wall-clock bound.

This is cooperative deadline enforcement, not arbitrary C++ thread
preemption. A single Wasmtime compilation call cannot currently be forcibly
interrupted by this callback contract. A hard wall-clock boundary for hostile
compilation requires a supervised worker process or a verified engine
interruption mechanism. See [execution latency isolation](EXECUTION_LATENCY_ISOLATION.md)
for guarantees, limitations and the required saturation/timeout test matrix.
