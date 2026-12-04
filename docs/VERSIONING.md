# Overhauled versioning

## Release state

- **Latest published GitHub release:** [v1.12.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.12.0) (published 2026-12-01). No binary assets are manually attached.
- **CMake project version:** 1.13.0 (release candidate; not yet published).
- **Conan recipe version:** 1.13.0 candidate; remote upload is not claimed.
- **Root vcpkg manifest:** 1.13.0 candidate; the external vcpkg registry remains separately pinned to 1.6.0.
- **Published vcpkg registry baseline and Homebrew formula:** remain pinned to the last verified immutable source/archive baseline (1.6.0); no 1.13.0 registry port or formula update is included.
- **Package identity:** OverhauledTensorRuntime / nvlink_placement.
- **External package uploads:** no Conan remote upload, vcpkg registry publication, Homebrew update, Debian/RPM repository or other package-manager publication is implied by GitHub release metadata.

## Version assessment

The published v1.12.0 release adds deadline-aware authenticated WASM handoff activation and an opt-in bounded supervised worker-process primitive. Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities remain unchanged. The next 1.13.0 candidate adds the optional native mTLS HTTP transport adapter; it does not replace the existing broker protocol.

- Advance the CMake project version, Conan recipe version, and root vcpkg manifest together to 1.11.2.
- Refresh release/versioning/package documentation so the latest published tag and any future proposed version are clearly distinguished.
- Keep the vcpkg Git registry and Homebrew formula pinned to the verified 1.6.0 archive. The root manifest is not itself a registry publication.
- Preserve all BRK1, BRK2, WSM1, NXR1 and MED1 wire identities and all library behavior.

This patch increment is not a feature release and does not add a new crawler API, broker operation, GPU/NPU path, or automatic YuKKi-OS integration. YuKKi-OS consumes Overhauled through explicitly configured compatible endpoints; the two repositories remain separately versioned.

## v1.12.0 published release assessment

The published v1.12.0 is a minor feature release for the authenticated WASM handoff and worker-process boundary:

- Activation admission uses a non-blocking lock and reports `activation_busy` rather than waiting behind another activation.
- Validation and activation callbacks receive a shared monotonic deadline; the runtime bridge checks between module compilations and before atomic publication.
- The opt-in `WasmWorkerSupervisor` starts an operator-configured executable directly, bounds concurrent jobs and IPC bytes, applies POSIX address-space/CPU/file-descriptor/core limits, enforces a parent-side wall-clock deadline, kills the worker process group on timeout/output overflow and reaps the child.
- The worker runner is not yet connected to production Wasmtime compilation/activation. It is not a complete sandbox: filesystem/network namespaces, seccomp, UID/GID dropping and Windows Job Objects remain future work. Do not describe the current runtime bridge as hard-preemptible or multi-tenant isolated.
- Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities remain unchanged.

The latest published release is v1.12.0. The next candidate is 1.13.0 and must pass its ingress-specific CI and package checks before a tag is created.



## v1.13.0 candidate assessment

The proposed 1.13.0 is a transport feature release that adds a native opt-in TLS 1.3 mTLS HTTP adapter for the authenticated WASM handoff receiver:

- It exposes only the prepare, chunks and activate v1 POST routes and adapts typed requests into the existing HandoffReceiver state machine. It does not modify BRK1/BRK2 framing or add an ordinary broker-listener route.
- TLS validates a client certificate against the configured CA. The SHA-256 fingerprint of the client leaf is mapped to one tenant/domain and a provisioned Ed25519 sender issuer, subject and key ID. The X-Yukki-Domain header is compared with that mapping but never authenticates a tenant by itself.
- TLS identity and signed-message identity are separate checks. The receiver continues to verify sender signature, publisher provenance, audience, lifetime, replay state, artifact digests and runtime policy.
- The adapter bounds body sizes (prepare 1 MiB, chunks 6 MiB, activation 16 KiB), headers (16 KiB), connection workers (1..=64), queued connections (1..=128), per-connection request count and socket timeouts. A 32 MiB per-session reservation against a 1 GiB handoff-executor retained-memory budget caps concurrently admitted sessions at 32.
- Enable only with BUILD_BROKER=ON, ENABLE_WASM_HANDOFF=ON and ENABLE_WASM_HANDOFF_HTTP=ON. It requires Boost.JSON >=1.75 and OpenSSL SSL in addition to the existing receiver dependencies.
- The Linux-only wasm_handoff_httpd bootstrap installs no runtime activation callback and sets Wasmtime unavailable; it cannot activate workloads. Replay journal persistence does not persist staged artifact bytes, prepared sessions or runtime state. The shared-Store Wasmtime runtime remains unsuitable as a hostile multi-tenant sandbox.

## Compatibility and security boundaries

- The standalone crawler_metrics library accepts caller-normalized page observations. It does not fetch URLs, parse HTML, authenticate sources, or add broker routes.
- The multivariate_stats library accepts normalized numeric observations only. It does not handle raw page bodies, establish provenance or authorization, or add a BRK operation.
- Pairwise sample counts can differ between matrix cells and must accompany covariance/correlation values.
- Accumulators are not internally synchronized. Use one accumulator per worker/NUMA shard and merge at a controlled barrier.
- Existing BRK1/BRK2/WSM1/NXR1/MED1 identities remain unchanged.
- BRK1/BRK2 broker framing is not transport authentication. The new opt-in native TLS 1.3 mTLS HTTP listener protects only the dedicated WASM handoff routes; ordinary BRK TCP still needs a trusted network or external authenticated TLS proxy. The HTTP listener is separate from the BRK listener.
- The optional replay journal persists accepted nonces, not staged artifacts, prepared deployments, or active runtime state.
- The optional Wasmtime C API composition runtime shares a Store/resource domain; it is not a multi-tenant sandbox.
- CUDA, TensorRT, Ethos-U85 and NVLink hardware features remain separately gated. CPU-only CI does not validate physical accelerator hardware.
- External vcpkg/Homebrew recipes remain pinned to the verified 1.6.0 source archive until exact source checksums and downstream package validation are available.

## Release verification and future distribution process

The v1.12.0 tag and GitHub Release were published on 2026-12-01. No binary assets are manually attached. The CMake, Conan and root vcpkg metadata are versioned at 1.11.2; this does not publish to external package managers. For a future external package update, use the following validation steps:

1. Re-run the native Overhauled CI suite against the exact tagged source, including compiler warnings, unit/CTest, BRK2 conformance, worker-fabric saturation and paired YuKKi-OS interoperability.
2. Require ASan/UBSan validation and package-consumer smoke tests against the 1.12.0 CMake install/export surface.
3. Validate the Conan recipe with a local conan create . --build=missing against the published 1.12.0 metadata; do not upload to a remote.
4. Validate root vcpkg manifest syntax and ensure future changes do not silently alter the published vcpkg registry baseline or Homebrew formula.
5. Confirm CMake, Conan and root vcpkg version fields all equal 1.12.0.
6. Confirm no runtime implementation, public headers, dependencies, or protocol identities changed.
7. For a future external-registry/formula update, calculate checksums from the immutable v1.12.0 source archive and validate downstream consumers before changing the separately maintained registry/formula files.

## Published release history

- v1.13.0 — release candidate only; opt-in TLS 1.3 mTLS HTTP ingress for signed WASM handoff, with bounded sessions and tenant-to-certificate/sender binding. Not yet tagged or published.
- v1.12.0 — published 2026-12-01; deadline-aware handoff activation and bounded supervised worker-process primitive.

- v1.11.2 — published 2026-11-28; CMake, Conan and root vcpkg metadata synchronization plus documentation refresh. No manually attached binary assets; no external registry upload implied.
- v1.11.1 — published 2026-11-27; metadata synchronization and audience-focused documentation. No binary assets attached; external package registries remain on their separately verified baselines.
- v1.11.0 — published 2026-11-26; fixed-memory online pairwise covariance and Pearson correlation for up to 32 numeric dimensions, with pairwise sample counts.
- v1.10.0 — published 2026-11-26; standalone CPU-only crawler_metrics accumulator for normalized page observations.
- v1.9.0 — published 2026-11-26; bounded broker sessions, loopback-only sidecar routing and optional replay-nonce journaling.
