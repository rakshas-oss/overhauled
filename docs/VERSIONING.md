# Overhauled versioning

> **Plain-language guide:** A tag pins a release; CI checks software builds and tests. Publishing, performance measurements and hardware qualification are separate. See the [glossary of abbreviations and terms](GLOSSARY.md).

## Release state

- **Latest GitHub release:** [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) (published 2026-12-26 UTC), exact source commit [`ae105ffe9455`](https://github.com/rakshas-oss/overhauled/commit/ae105ffe94553cb239c0b3da108550ad0cc47ea8). GitHub source archives are available; no manually attached binary assets. The Rust implementation remains experimental and opt-in.
- **Previous published release:** [v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) (published 2026-12-25 UTC); remains the pinned Overhauled side of the YSP1 reference pair.
- **CMake project version:** 1.22.0 (published source; C++ default, Rust opt-in).
- **Conan recipe version:** 1.22.0 (published source); no remote upload is claimed.
- **Root vcpkg manifest:** 1.22.0 (published source). The separately maintained vcpkg registry port, baseline and Homebrew formula remain at their independent 1.6.0 source/archive baseline.
- **Immutable-tag caveat:** Published tags remain immutable. The v1.22.0 tag snapshot records its originally planned preview posture; GitHub release metadata was promoted to Latest without moving the tag. Main records the current publication state. Registry, formula and package-server publication are separate actions.
- **Package identity:** OverhauledTensorRuntime / nvlink_placement.
- **External package uploads:** no Conan remote upload, vcpkg registry publication, Homebrew update or Debian/RPM repository publication is implied.

## Branch and release baseline

- **Latest published source:** [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) ([`ae105ffe9455`](https://github.com/rakshas-oss/overhauled/commit/ae105ffe94553cb239c0b3da108550ad0cc47ea8)).
- **Previous pinned reference source:** [`v1.21.0`](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) ([`d92e3b8ad937`](https://github.com/rakshas-oss/overhauled/commit/d92e3b8ad9372a7c6b69c9fffee837399e2124ea)).
- **Maintenance branch:** No `release/v1.21.0` branch was present at verification; use the tag. The earlier [`release/v1.20.0`](https://github.com/rakshas-oss/overhauled/tree/release/v1.20.0) branch remains separate.
- **Development branch:** [`main`](https://github.com/rakshas-oss/overhauled/tree/main) — may contain later fixes; not itself a released baseline.

Use the immutable tag for reproducible checkouts and citations. A separate maintenance branch, if created, should start at the exact published commit; `main` remains the integration branch. Older releases remain accessible by tag and need no extra branch unless maintenance warrants one.

## v1.22.0 Rust migration preview

The merged migration baseline is [PR #176](https://github.com/rakshas-oss/overhauled/pull/176) at [`5f31c6284170`](https://github.com/rakshas-oss/overhauled/commit/5f31c62841709a03d337fbe8dd9556a8decb8391) (2026-12-26 UTC). Version [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) is published as the latest GitHub source release. The Rust path remains experimental and opt-in; this is not a stable Rust cutover. The tag pins the release-preparation merge [PR #177](https://github.com/rakshas-oss/overhauled/pull/177) at [`ae105ffe9455`](https://github.com/rakshas-oss/overhauled/commit/ae105ffe94553cb239c0b3da108550ad0cc47ea8). CMake, Conan and root vcpkg metadata are synchronized to 1.22.0; the private Rust crate remains 0.1.0, Unity UPM 0.3.0, and independent registry/formula 1.6.0.

The Rust path is opt-in on native Linux static broker builds. The default C++ runtime and its original public interfaces and protocol identities are retained. The preview adds borrowed BRK1/BRK2 request decoders, bounded broker budget, host vector math, NXR1 wire support, pairwise statistics, CSR validation, CPU Lanczos orchestration, NUMA lane selection and selected media packet codecs. The extended-precision numerical kernels, native device SDKs, service lifecycle, queue ownership, authenticated transport and sandboxing remain native.

[PR parity CI](https://github.com/rakshas-oss/overhauled/actions/runs/52006369133) passed 21 Rust tests in debug and release on Linux and Windows, both Linux C++ configurations (29 tests each), and installed consumer checks. [Corrected SYCL CI](https://github.com/rakshas-oss/overhauled/actions/runs/52007221440) compiled and passed two runnable tests; the physical-device test was skipped. These results apply to the tested PR revisions. The merged and release-preparation checks are separate; macOS, physical hardware, release A/B performance and final paired qualification are not established by those results. See [migration scope and exit criteria](RUST_MIGRATION.md).

The pinned YSP1 reference release pair remains Overhauled v1.21.0 / YuKKi-OS v6.32.0. No change to the separate Stovecoil release, package registry, C++ default, or protocol identity is implied.

## v1.21.0 published scope

Release-preparation merge: [`d92e3b8ad937`](https://github.com/rakshas-oss/overhauled/commit/d92e3b8ad9372a7c6b69c9fffee837399e2124ea) ([PR #174](https://github.com/rakshas-oss/overhauled/pull/174)). The worker landed in PR #173; [PR #169](https://github.com/rakshas-oss/overhauled/pull/169) workflow syntax/WasmEdge repairs are also included.

**Published release pair (2026-12-25 UTC):** [YuKKi-OS v6.32.0](https://github.com/rakshas-oss/YuKKi-OS/releases/tag/v6.32.0) ([`5ec10b38579e`](https://github.com/rakshas-oss/YuKKi-OS/commit/5ec10b38579eb5c47c83b79db16fee99f3a75d2b)) and [Overhauled v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) ([`d92e3b8ad937`](https://github.com/rakshas-oss/overhauled/commit/d92e3b8ad9372a7c6b69c9fffee837399e2124ea)) include the opt-in YSP1 CPU numerical reference from [YuKKi-OS #330](https://github.com/rakshas-oss/YuKKi-OS/pull/330) and [Overhauled #173](https://github.com/rakshas-oss/overhauled/pull/173). Earlier paired conformance tested Overhauled revision [`5e2fd392`](https://github.com/rakshas-oss/overhauled/commit/5e2fd3924931812f5bd52981d989809983473ce0); the v6.32.0 workflow pins merged worker revision [`7002c173`](https://github.com/rakshas-oss/overhauled/commit/7002c1738bc007822d36d6f231cc736a7eeeafac). Source publication does not imply full CI or physical multi-host/accelerator qualification.

The reference implementation uses a central coordinator to send full vectors and row-local compressed sparse row (CSR) shards sequentially to mutually authenticated TLS 1.3 CPU workers. It gathers complete rounds, performs global reductions and Lanczos iteration, verifies the final residual against the original matrix locally, and supports cooperative cancellation, absolute deadlines and fresh-attempt restart. It does not remotely preempt admitted CPU work or implement durable checkpoints, reassignment, persistent device-resident shards or peer halo exchange.

[Worker conformance CI](https://github.com/rakshas-oss/overhauled/actions/runs/51740597201) and the [paired coordinator test](https://github.com/rakshas-oss/YuKKi-OS/actions/runs/51741293065) passed for the pinned revisions. See [YSP1 worker guide](NUMERICAL_SPMV_TRANSPORT.md). CMake, Conan and root vcpkg are 1.21.0 in the published source, with independent Unity UPM 0.3.0 and registry/formula baseline 1.6.0 unchanged; this is not production, hardware or external package qualification.

The release-preparation PR's [numerical SpMV](https://github.com/rakshas-oss/overhauled/actions/runs/51748433797), [Conan validation](https://github.com/rakshas-oss/overhauled/actions/runs/51748433716) and [package consumer](https://github.com/rakshas-oss/overhauled/actions/runs/51748433760) runs passed. Track the tagged-baseline [main-push numerical CI](https://github.com/rakshas-oss/overhauled/actions/runs/51748662468) and [aggregate CI](https://github.com/rakshas-oss/overhauled/actions/runs/51748662336), which had not completed at verification.

## v1.20.0 published scope

Development baseline: [`eae28e7f`](https://github.com/rakshas-oss/Overhauled/commit/eae28e7f9f380c69b148f7e566973982fa4c1e03).

The v1.20.0 release includes the YCSR1 CPU Lanczos benchmark from the superseded, untagged 1.19.1 patch candidate; opt-in SYCL/DPC++ backend and YuKKi-OS placement hints ([#158](https://github.com/rakshas-oss/overhauled/pull/158), [#159](https://github.com/rakshas-oss/overhauled/pull/159), [#160](https://github.com/rakshas-oss/overhauled/pull/160)); optional WasmEdge runtime ([#161](https://github.com/rakshas-oss/overhauled/pull/161)); and shared Chaos runtime telemetry contracts/adapters ([#163](https://github.com/rakshas-oss/overhauled/pull/163), [#165](https://github.com/rakshas-oss/overhauled/pull/165)). The Unity package `com.rakshas.overhauled` 0.3.0 ([#167](https://github.com/rakshas-oss/overhauled/pull/167)) adds the native CPU Math Fabric bridge, Unity Job System integration, and optional bounded SYCL device-USM simulation sessions with explicit buffer transfers and completion tickets. This is not automatic accelerator selection, Unity graphics-resource sharing, or proof of hardware or Unity Editor/player qualification. Existing CPU defaults, broker policy and protocol identities remain unchanged.

CMake, Conan and the root vcpkg manifest are aligned at 1.20.0. The independent vcpkg/Homebrew 1.6.0 archive baseline is unchanged; the GitHub release does not imply an external package upload. The paired YuKKi-OS v6.31.0 and Stovecoil v0.2.0 releases are independently versioned; the UPM package remains 0.3.0.

| Working factor | In release | Evidence boundary |
|---|---|---|
| CPU/broker/Math Fabric | CPU reference kernels and existing bounded broker contracts; YCSR1 fixture benchmark | No universal performance claim |
| Optional heterogeneous runtimes | CUDA/NPU paths, SYCL/DPC++, WasmEdge and Unity CPU/SYCL bridge | Opt-in, platform-gated; no guarantee of physical accelerator or shared Unity graphics resources |
| CI and post-tag repair | Tag predates [PR #169](https://github.com/rakshas-oss/overhauled/pull/169). On the later main commit, [workflow syntax validation](https://github.com/rakshas-oss/overhauled/actions/runs/51687903834), ASan/UBSan, Wasmtime and authenticated handoff passed | [Post-tag aggregate CI](https://github.com/rakshas-oss/overhauled/actions/runs/51687903752) failed in optional WasmEdge. Do not describe the tag or main as fully qualified. |

---

## v1.19.0 published release assessment

The published v1.19.0 release consolidates heterogeneous sparse-eigensolver execution: CUDA-resident and multi-device sparse Lanczos paths, opt-in NPU-backed sparse Lanczos orchestration, and bounded NPU SpMV adapters for supported Qualcomm QNN HTP (Windows ARM64) and Linux Ethos-U85 configurations. CPU reference behavior, bounded execution, cancellation, exact CPU residual verification, broker defaults and BRK1/BRK2 identities remain in force. Generic CI compilation does not imply physical accelerator hardware execution.

## v1.18.0 published release assessment

The published v1.18.0 release includes the standalone CPU-only RTP/RTCP media transport codec, bounded YKRF/1 fragmentation/reassembly for complete YKMC/MED1 frames, the media codec adapter contract and the optional NVENC H.264/H.265 backend. NVENC accepts caller-owned CUDA-device NV12/P010 surfaces and uses bounded synchronous single-frame submission. It requires CUDA and the NVIDIA Video Codec SDK. The release does not claim codec-specific RTP packetization, AV1, D3D11-native input, asynchronous multi-frame submission, SRTP, RTSP or feedback-driven bitrate adaptation.

The v1.19.0 tag and GitHub Release are published and immutable. Conan remote, vcpkg registry, Homebrew and package-server publication remain separate.

---

## v1.17.0 published release assessment

The published v1.17.0 release integrates Math Fabric as an in-process computational subsystem. The public target is `Overhauled::math_fabric`; the umbrella header exposes allocation-free CPU reference kernels, the existing multivariate statistics API, capability-described backend selection and prepared matrix-tile execution.

Backend selection is a capability filter over a caller-owned list of initialized backends, not a predictive cost model. It checks operation, scalar type, memory domains, alignment, strides, asynchronous execution, peer memory and mixed-domain support. A preferred backend is selected only when it satisfies the request; mandatory preference fails closed. Selection does not instantiate backends, migrate/copy buffers, or promise that an accelerator adapter exists.

Prepared matrix plans validate matrix views and output overlap before execution. Callers may dispatch disjoint tiles to the existing worker fabric; the plan itself creates no thread pool, broker hop, hidden synchronization or allocation. The initial CPU kernels remain synchronous, deterministic reference operations. The release does not claim physical accelerator execution or alter BRK1/BRK2/WSM1/NXR1/MED1 identities.

Adversarial tests cover invalid pointers and dimensions, stride/address overflow, non-finite inputs, arithmetic overflow, overlapping buffers, out-of-range tiles, missing backend capabilities and strict no-fallback requests. The standalone microbenchmark is opt-in and CPU-only; it reports direct kernel timings but is not a broker, GPU/NPU or end-to-end application benchmark.

CMake, Conan and the root vcpkg manifest are aligned to 1.17.0. External package registries and the separately maintained 1.6.0 vcpkg/Homebrew baseline are not advanced by this GitHub source release. The v1.17.0 tag and GitHub Release are published and immutable.


## v1.16.0 published release assessment

The published v1.16.0 release adds the optional distributed crawler frontier coordinator and prepared-work dispatch adapter. `CrawlFrontier` provides bounded atomic URL admission, normalized URL deduplication, hostname lease pacing, short-lived fenced leases, retry/reassignment and true frontier-exhaustion reporting. The `crawl-fabric/1` HTTP service requires TLS 1.3 mutual authentication and maps each client-certificate fingerprint to one tenant and worker identity. The optional Linux daemon and embeddable server are both available behind `ENABLE_CRAWL_FRONTIER_HTTP=ON`.

`CrawlWorkerDispatchAdapter` is a separate C++ embedding API that submits application-prepared bounded work through the existing `ClassWorkerPool`, worker classes, NUMA queues and `WorkerAdmissionBudget`; heartbeat renewal covers queued and executing work. It does not fetch URLs or receive HTML. YuKKi-OS remains the fetch authority and keeps YCR1 extraction and optional YCE1 `--execute-wasm` page processing local to its workers. The coordinator receives URL metadata and lease lifecycle messages only.

The coordinator is bounded and in-memory, not durable job storage. Lease expiry can reassign work, so the contract is at-least-once rather than exactly-once. The feature adds no BRK1/BRK2 operation or wire-field change. The v1.16.0 tag and GitHub Release are published and immutable; external package publication is separate.

## v1.15.0 published release assessment

The v1.15.0 release extends allocator-verified generic BRK2 payload placement from Linux to native Windows/MSVC and macOS. Windows uses `VirtualAllocExNuma` and per-page `QueryWorkingSetEx` verification; macOS uses `mmap`/`mincore` residency snapshots only and never reports NUMA-node placement. The arena remains scoped to broker-owned generic compute payloads; crawler buffers, WASM linear memory and caller-owned datasets remain outside it. The v1.15.0 tag and GitHub Release are published; external package channels remain separate.

## v1.14.0 published release assessment

The v1.14.0 release delivered the Linux generic-compute BRK2 payload arena described in the release notes. Its allocator is lazily initialized for explicit field 14 requests, uses bounded page-aligned leases, applies policy before first touch and verifies the exact lease with `move_pages`. Windows/MSVC and macOS were not yet supported in that release; the v1.15.0 tag-preparation change adds their platform-specific backends without changing the wire contract.

## Version assessment

The published v1.12.0 release adds deadline-aware authenticated WASM handoff activation, non-blocking activation admission and an opt-in bounded supervised worker-process primitive. CMake, Conan and the root vcpkg manifest at the published tag are 1.12.0. The release does not imply an external package upload or alter the separately maintained vcpkg/Homebrew baseline (1.6.0).

The published v1.13.0 adds a separate optional native TLS 1.3 mTLS HTTP ingress for the existing WASM handoff receiver. It exposes only the prepare, chunks and activate v1 POST routes; binds each client leaf-certificate fingerprint to a configured tenant and expected Ed25519 sender tuple; and continues to verify signed deployment intent, publisher provenance, audience, expiry, replay state and artifact digests. It does not replace BRK1/BRK2, add a BRK listener route, or modify BRK1/BRK2/WSM1/NXR1/MED1 wire identities. The HTTP feature is OFF by default and adds Boost.JSON/OpenSSL SSL dependencies only when enabled. YuKKi-OS remains a separately versioned control-plane/client project.



## v1.12.0 published release assessment

The published v1.12.0 is a minor feature release for the authenticated WASM handoff and worker-process boundary:

- Activation admission uses a non-blocking lock and reports `activation_busy` rather than waiting behind another activation.
- Validation and activation callbacks receive a shared monotonic deadline; the runtime bridge checks between module compilations and before atomic publication.
- The opt-in `WasmWorkerSupervisor` starts an operator-configured executable directly, bounds concurrent jobs and IPC bytes, applies POSIX address-space/CPU/file-descriptor/core limits, enforces a parent-side wall-clock deadline, kills the worker process group on timeout/output overflow and reaps the child.
- The worker runner is not yet connected to production Wasmtime compilation/activation. It is not a complete sandbox: filesystem/network namespaces, seccomp, UID/GID dropping and Windows Job Objects remain future work. Do not describe the current runtime bridge as hard-preemptible or multi-tenant isolated.
- Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities remain unchanged.

The v1.13.0 GitHub tag and release were published on 2026-12-04. No binary assets are manually attached. The immutable tag snapshot retains 1.12.0 in CMakeLists.txt, conanfile.py and vcpkg.json because metadata synchronization landed on main after tag creation; the tag was not rewritten. Main now reports 1.13.0 in those files. This does not imply an upload to external package managers.



## v1.13.0 published release assessment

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

The v1.12.0 tag and GitHub Release were published on 2026-12-01. No binary assets are manually attached. The CMake, Conan and root vcpkg metadata for the published release are versioned at 1.12.0; this does not publish to external package managers. For a future external package update, use the following validation steps:

1. Re-run the native Overhauled CI suite against the exact tagged source, including compiler warnings, unit/CTest, BRK2 conformance, worker-fabric saturation and paired YuKKi-OS interoperability.
2. Require ASan/UBSan validation and package-consumer smoke tests against the 1.12.0 CMake install/export surface.
3. Validate the Conan recipe with a local conan create . --build=missing against the published 1.12.0 metadata; do not upload to a remote.
4. Validate root vcpkg manifest syntax and ensure future changes do not silently alter the published vcpkg registry baseline or Homebrew formula.
5. Confirm CMake, Conan and root vcpkg version fields all equal 1.12.0.
6. Confirm the 1.12.0 package recipe builds the exact tagged source and that optional features are advertised only when their Boost/OpenSSL dependencies and CMake gates are enabled; preserve all existing BRK1/BRK2/WSM1/NXR1/MED1 protocol identities.
7. For a future external-registry/formula update, calculate checksums from the immutable v1.12.0 source archive and validate downstream consumers before changing the separately maintained registry/formula files.

## Published release history
- v1.22.0 — published 2026-12-26 and promoted to Latest on the same immutable source tag; experimental Rust core, C++ default retained.
- v1.21.0 — published 2026-12-25; opt-in authenticated CPU numerical worker (YSP1).
- v1.20.0 — published 2026-12-24; optional runtime backends and Unity SDK.
- v1.19.0 — published 2026-12-07; heterogeneous sparse eigensolver release with CUDA and supported NPU execution paths.
- v1.18.0 — published 2026-12-07; RTP/RTCP media transport, YKRF/1 framing, codec adapter contract and optional NVENC backend.

- v1.17.0 — published 2026-12-06; in-process Math Fabric API, prepared matrix-tile execution, adversarial validation and opt-in CPU microbenchmark. No manually attached binary assets; external package publication remains separate.
- v1.16.0 — published 2026-12-05; opt-in bounded distributed crawler frontier coordinator, TLS 1.3 mTLS service and prepared-work dispatch adapter.
- v1.15.0 — published 2026-12-04; Windows/MSVC payload placement and macOS resident-page verification backend.
- v1.13.0 — published 2026-12-04; opt-in TLS 1.3 mTLS HTTP ingress for signed WASM handoff, with bounded sessions and tenant-to-certificate/sender binding.
- v1.12.0 — published 2026-12-01; deadline-aware handoff activation and bounded supervised worker-process primitive.

- v1.11.2 — published 2026-11-28; CMake, Conan and root vcpkg metadata synchronization plus documentation refresh. No manually attached binary assets; no external registry upload implied.
- v1.11.1 — published 2026-11-27; metadata synchronization and audience-focused documentation. No binary assets attached; external package registries remain on their separately verified baselines.
- v1.11.0 — published 2026-11-26; fixed-memory online pairwise covariance and Pearson correlation for up to 32 numeric dimensions, with pairwise sample counts.
- v1.10.0 — published 2026-11-26; standalone CPU-only crawler_metrics accumulator for normalized page observations.
- v1.9.0 — published 2026-11-26; bounded broker sessions, loopback-only sidecar routing and optional replay-nonce journaling.
