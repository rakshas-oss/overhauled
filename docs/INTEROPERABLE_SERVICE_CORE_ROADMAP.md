# Interoperable Service Core — Overhauled implementation roadmap

**Status:** implementation roadmap synchronized to published v1.13.0 and the unreleased v1.14.0 candidate for verified Linux generic-compute NUMA payload placement. The separate WASM handoff path now has an optional TLS 1.3 mTLS HTTPS ingress. This does not add TLS to the ordinary BRK1/BRK2 listener or imply HELLO negotiation of transport security.

Overhauled owns the C++ execution plane: BRK1/BRK2 listener, session admission, broker dispatch, worker scheduling, runtime activation, cancellation execution, and applied placement reporting. YuKKi-OS owns workload policy, authenticated peer discovery, and the Rust-side broker client.

## Compatibility and trust invariants

- Preserve BRK1, BRK2, WSM1, NXR1, MED1, and YKMC identities and existing required fields.
- HELLO is optional and additive. It confirms capabilities and the listener's already-selected security profile; it must not negotiate TLS over plaintext.
- WAN listeners must reject plaintext. LAN and loopback policies are explicit deployment settings, not inferred from source IP or discovery labels.
- The ordinary broker data plane must not become a prerequisite for untrusted stream ingestion to possess an executable-artifact publisher key.
- Requested backend, NUMA node, or locality intent is not evidence of applied placement. Responses report only observed execution and successful affinity.
- Never accept peer-supplied precompiled Wasmtime artifacts for deserialization; compile verified source modules locally.

- The standalone `Overhauled::crawler_metrics` C++ library is available for caller-supplied normalized page observations. It is CPU-only, constant-memory, independent of BRK framing, and not automatically wired to the YuKKi-OS crawler; it does not accept raw HTML or imply accelerator dispatch.

## Verified starting point

- The broker supports BRK1/BRK2 framing and bounded per-connection in-flight requests.
- The server currently tracks a thread per client session; it is not yet an event-driven or bounded worker-pool session I/O implementation.
- The authenticated WASM handoff receiver is exposed through the opt-in TLS 1.3 mTLS HTTPS listener for prepare/chunks/activate. It remains separate from the ordinary BRK1/BRK2 listener.
- The HTTP listener binds the TLS client-certificate fingerprint to a configured tenant and expected signed sender tuple. The standalone Linux bootstrap has no runtime activation callback.
- The optional replay journal persists consumed nonces, but staged artifact bytes, prepared sessions and active runtime state are not durable; restart-safe deployment remains open.
- BRK2 request field 14 and response field 13 are now applied by a bounded Linux arena backend for the generic compute payload. `honored` requires `move_pages` verification of every page in the exact active lease. NXR1/MED1/WSM1 remain unsupported scope. Windows/MSVC and macOS intentionally return `allocator_unavailable` fallback for `prefer` and reject mandatory modes; CPU affinity and topology discovery are not memory-placement proof.
- Runtime interruption, cancellation acknowledgement, and durable handoff replay must be treated as separate acceptance gates, not assumed from API presence.

## Paired Cargo lockfile contract

YuKKi-OS owns the Rust manifests and checked-in lockfiles; Overhauled remains a C++/CMake project and does not acquire a Cargo dependency of its own. The paired interoperability workflow now runs `cargo metadata --locked` for YuKKi-OS's root, guest-worker, and browser-wasm manifests before BRK conformance and live Rust-to-C++ traffic. This catches an incomplete or stale Rust dependency graph without allowing CI to rewrite lockfiles.

The November 26, 2026 YuKKi-OS incident was repaired by restoring the missing `rand 0.9.5` package record in [YuKKi-OS PR #184](https://github.com/rakshas-oss/YuKKi-OS/pull/184), merged at `39bb428cb35e159e23c4a56fd345bcc185f1e89c`. The failure was on the Rust side: `tungstenite 0.29.0` still referenced the deleted package record. It caused `--locked` validation and the RustSec audit's dependency-tree resolution to fail before meaningful paired interoperability testing.

Restoring that package record repairs graph integrity; it does not resolve the separate low-severity Aikido advisory `AIKIDO-2026-875754` reported for `rand 0.9.5`'s `UniformChar` deserialization path. Keep this visible as a YuKKi-OS dependency-upgrade item; do not attempt to fix it by deleting lockfile entries or bypassing audit. Overhauled's paired gate must continue to run with `--locked` so it detects future regressions at the interoperability boundary.

## Work packages

### OH0 — Bounded broker session I/O

- Replace thread-per-client session serving with a bounded event-driven or fixed worker-pool model; do not use the compute worker pools as socket-I/O workers.
- Preserve per-client in-flight limits, process-wide request and memory admission budgets, exact frame reads, socket deadlines, and graceful shutdown.
- Make max clients, session-I/O workers, pending requests, and queue limits configurable with safe upper bounds.
- Keep BRK1 and BRK2 listeners interoperable and preserve multi-request connection behavior.
- Tests: slowloris/partial-frame, concurrent sessions, disconnect during execution, saturation, shutdown, and bounded thread/memory counts.

### OH1 — Shared contract, HELLO, and CANCEL

- Consume a single normative contract repository or pinned contract package for schemas and executable fixtures.
- Audit existing message-type assignments and reserved values before assigning HELLO/CANCEL IDs. Do not assume proposed values are free.
- Implement Rust and C++ codecs from the same fixtures.
- HELLO confirms schema versions, frame limits, feature bits, observed transport profile, and authenticated peer key ID.
- CANCEL is cooperative: remove queued work where safe; interrupt running WASM only when fuel/epoch interruption is enabled; report GPU work as too late when it cannot be preempted.
- Emit a new cancellation status only to peers that negotiated it.
- Tests: no-HELLO compatibility, old-client enum safety, cancellation races, unknown fields, and shared corpus.

### OH2 — Authenticated control plane

The dedicated handoff HTTPS listener is implemented in v1.13.0. This work
package remains for the general BRK1/BRK2 broker transport; the raw broker
listener is still unauthenticated and separately protected by a trusted
network or the existing stunnel mTLS sidecar. Do not treat the handoff HTTPS
listener or a HELLO capability bit as TLS for BRK traffic.

- Add optional mTLS 1.3 listener profiles for loopback, LAN, and WAN.
- WAN profile must refuse plaintext; profile is fixed by listener configuration and confirmed, not selected, by HELLO.
- Propagate and audit the authenticated BRK peer identity for broker authorization and key rotation.
- Replace shared mesh PSK authorization with per-peer identities and key rotation in coordination with YuKKi-OS.
- Expose the observed transport profile and peer key ID to authorized diagnostics without leaking private key material.

### OH3 — Handoff execution and runtime safety

The v1.13.0 mTLS HTTPS listener and certificate-to-tenant/sender binding are
implemented. Remaining work is to qualify the complete deployment lifecycle
and durable state semantics:

- Route eligible WSM1 tasks through the runtime bridge only after the task-to-release binding and execution contract are specified; preserve existing WSM1 semantics.
- Move module compilation off the receive path into a bounded compile pool with limits on concurrent compiles, input bytes, and wall time.
- Cache only locally compiled artifacts keyed by verified module digest.
- Persist staged artifacts, prepared sessions and active-release metadata transactionally; the current replay journal persists consumed nonces only.
- Add Wasmtime fuel or epoch interruption and connect it to negotiated CANCEL.
- State the current operator-trusted-code boundary until per-tenant isolation is implemented.

### OH4 — Scale, locality, and operations

- Add zone-scoped discovery metadata and bounded seed/relay behavior in coordination with YuKKi-OS.
- Extend allocator-verified apply-and-report to Windows/MSVC and macOS only when each native allocator can enforce placement on the exact payload buffer and a supported page-residency query can verify it. Until then, keep `prefer` fallback and mandatory-mode rejection; never infer memory placement from CPU affinity.
- Add health endpoints that distinguish ready, draining, degraded, and failed states.
- Export session, queue wait, service time, backend, worker, applied NUMA, compile, handoff, and cancellation metrics.
- Keep stream-ingress flood controls independently configurable and bounded; bulk array data must use an explicitly provisioned bulk-data path rather than the untrusted-stream defaults.
- Remove or complete placeholder drivers only after a real hardware qualification path exists.

## Implementation update — combined transport and handoff foundation

- YuKKi-OS now has a bounded persistent single-flight pool for BRK1/BRK2 sessions. `YUKKI_GPU_MAX_CONNECTIONS` defaults to 16 (1..256). `YUKKI_GPU_REQUIRE_MTLS_PROXY=true` additionally requires the configured endpoint to be a numeric loopback socket, so the client is routed through a local TLS terminator.
- Overhauled now hard-caps per-client session-I/O threads at 1,024, exposes `--max-clients`, and supports an explicit IPv4 `--bind-address`. Its `--require-mtls-proxy` mode rejects any non-loopback listener binding, so the raw broker socket remains local behind the TLS terminator.
- Optional `ReplayGuard` append-only journal records are fsync'd before a nonce is accepted and restored on process restart (0600 file mode on POSIX; apply restrictive ACLs on Windows). The journal is single-process and bounded at 64 MiB. Prepared artifact bytes and active-release state remain process-local; this change alone is not restart-safe artifact staging.
- `deploy/mtls/` provides stunnel client/server examples for BRK1/BRK2 TCP, requiring client certificates and TLS 1.3 with the broker bound to loopback. This sidecar profile does not forward the certificate fingerprint into the broker and is distinct from the v1.13.0 handoff HTTPS listener, which directly binds the client certificate to tenant and signed-sender identity.

For the ordinary BRK1/BRK2 service, a native in-process TLS listener, idle
connection expiry/keepalive, and fixed event-driven I/O workers remain future
gates. For WASM handoff, transactional durable artifact/session staging and
restart-safe active-state recovery remain future gates.

## Release gates

1. **A:** OH0 and OH1; shared corpus and live Rust/C++ interoperability green.
2. **B:** OH2; WAN plaintext refusal, identity pinning, and rotation tests green.
3. **C:** OH3; bounded compile, transactional staged/active state recovery, WSM1 invocation, drain/release, and runtime interruption tests green. The separate mTLS handoff listener already exists; its end-to-end activation and durable-state gates remain.
4. **D:** OH4; multi-zone scale, health/metrics, placement truthfulness, and stream-flood tests green.

No version bump or release tag is implied by this roadmap. Release numbers are assigned only after the relevant implementation and CI gates pass.
