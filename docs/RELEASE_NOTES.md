## v1.22.0 — latest source release, experimental Rust core (2026-12-26)

**Status:** [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) published on 2026-12-26 UTC and promoted from prerelease to Latest, pinned to [`ae105ffe9455`](https://github.com/rakshas-oss/overhauled/commit/ae105ffe94553cb239c0b3da108550ad0cc47ea8) ([PR #177](https://github.com/rakshas-oss/overhauled/pull/177)). The tag remains unchanged. v1.21.0 remains the previous published YSP1 reference baseline; no manually attached binaries. The C++ default, existing public interfaces, vendor SDKs and wire identities remain unchanged.

- Integrate the dependency-free Rust BRK1/BRK2 request path, bounded admission budget, host vector primitives, NXR1, statistics, CSR validation, complete bounded CPU Lanczos orchestration (native extended-precision dot and SpMV callbacks), NUMA lane selection and MED1/YKRF/RTP parsing components.
- Maintain native queue/thread/NUMA allocator ownership, device execution, response encoding, RTP reassembly, authenticated transport and WASM supervision. All Rust integration flags are OFF by default and the mixed C++/Rust build is native Linux/static only.
- Add strict Rust formatting, Clippy, debug/release tests and differential C++/Rust plus installed-consumer gates. Fix oneAPI initialization in the optional Unity SYCL job without disabling the compile or test steps ([PR #176](https://github.com/rakshas-oss/overhauled/pull/176)).
- Align CMake, Conan and root vcpkg metadata at 1.22.0. Private Rust crate 0.1.0, Unity UPM 0.3.0 and registry/formula 1.6.0 remain independent. No external package or binary upload is implied.

[PR parity CI](https://github.com/rakshas-oss/overhauled/actions/runs/52006369133) passed Linux/Windows Rust (21 tests per profile) and both Linux C++ configurations (29 CTest tests and an installed consumer each). [SYCL CI](https://github.com/rakshas-oss/overhauled/actions/runs/52007221440) passed compilation and two runnable tests; physical device test skipped. This is not a full Rust conversion, full cross-platform or accelerator qualification, release-mode throughput/latency result or new validated YuKKi-OS release pair.

[Build flags, remaining work and exit criteria](RUST_MIGRATION.md).

---

## v1.21.0 — published (2026-12-25) — authenticated numerical worker reference

**Published release pair (2026-12-25 UTC):** [YuKKi-OS v6.32.0](https://github.com/rakshas-oss/YuKKi-OS/releases/tag/v6.32.0) ([`5ec10b38579e`](https://github.com/rakshas-oss/YuKKi-OS/commit/5ec10b38579eb5c47c83b79db16fee99f3a75d2b)) and [Overhauled v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) ([`d92e3b8ad937`](https://github.com/rakshas-oss/overhauled/commit/d92e3b8ad9372a7c6b69c9fffee837399e2124ea)) include the opt-in YSP1 CPU numerical reference from [YuKKi-OS #330](https://github.com/rakshas-oss/YuKKi-OS/pull/330) and [Overhauled #173](https://github.com/rakshas-oss/overhauled/pull/173). Earlier paired conformance tested Overhauled revision [`5e2fd392`](https://github.com/rakshas-oss/overhauled/commit/5e2fd3924931812f5bd52981d989809983473ce0); the v6.32.0 workflow pins merged worker revision [`7002c173`](https://github.com/rakshas-oss/overhauled/commit/7002c1738bc007822d36d6f231cc736a7eeeafac). Source publication does not imply full CI or physical multi-host/accelerator qualification.

Add the separate, default-off Linux `numerical_spmv_httpd` service: TLS 1.3 mutual authentication, explicit leaf certificate and node binding, bounded YSP1 frames and stateless CPU row-local SpMV. Its [worker conformance tests](https://github.com/rakshas-oss/overhauled/actions/runs/51740597201) and [paired coordinator tests](https://github.com/rakshas-oss/YuKKi-OS/actions/runs/51741293065) passed. No remote preemption, accelerator residency, durable state, physical multi-host qualification or broker/crawler changes are implied. See [operator and wire guide](NUMERICAL_SPMV_TRANSPORT.md). CMake, Conan and root vcpkg metadata are 1.21.0; independent Unity UPM 0.3.0 and vcpkg/Homebrew 1.6.0 remain unchanged. Includes the [PR #169](https://github.com/rakshas-oss/overhauled/pull/169) workflow syntax/WasmEdge repair. [GitHub Release](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) is published. GitHub provides generated source archives; no manually attached binary assets were listed at the 2026-12-25 verification. External registry uploads remain separate. The release-preparation PR's [numerical SpMV](https://github.com/rakshas-oss/overhauled/actions/runs/51748433797), [Conan validation](https://github.com/rakshas-oss/overhauled/actions/runs/51748433716) and [package consumer](https://github.com/rakshas-oss/overhauled/actions/runs/51748433760) runs passed. Track the tagged-baseline [main-push numerical CI](https://github.com/rakshas-oss/overhauled/actions/runs/51748662468) and [aggregate CI](https://github.com/rakshas-oss/overhauled/actions/runs/51748662336), which had not completed at verification.

---

## v1.20.0 — optional runtime backends and Unity SDK (published 2026-12-24)

Development baseline: [`eae28e7f`](https://github.com/rakshas-oss/Overhauled/commit/eae28e7f9f380c69b148f7e566973982fa4c1e03).

The published v1.20.0 release includes the YCSR1 CPU Lanczos benchmark from the superseded, untagged 1.19.1 patch candidate; opt-in SYCL/DPC++ backend and YuKKi-OS placement hints ([#158](https://github.com/rakshas-oss/overhauled/pull/158), [#159](https://github.com/rakshas-oss/overhauled/pull/159), [#160](https://github.com/rakshas-oss/overhauled/pull/160)); optional WasmEdge runtime ([#161](https://github.com/rakshas-oss/overhauled/pull/161)); and shared Chaos runtime telemetry contracts/adapters ([#163](https://github.com/rakshas-oss/overhauled/pull/163), [#165](https://github.com/rakshas-oss/overhauled/pull/165)). The Unity package `com.rakshas.overhauled` 0.3.0 ([#167](https://github.com/rakshas-oss/overhauled/pull/167)) adds the native CPU Math Fabric bridge, Unity Job System integration, and optional bounded SYCL device-USM simulation sessions with explicit buffer transfers and completion tickets. This is not automatic accelerator selection, Unity graphics-resource sharing, or proof of hardware or Unity Editor/player qualification. Existing CPU defaults, broker policy and protocol identities remain unchanged.

CMake, Conan and the root vcpkg manifest are aligned at 1.20.0. The independent vcpkg/Homebrew 1.6.0 archive baseline is unchanged; GitHub release [v1.20.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.20.0) is published with no external package upload implied. The paired YuKKi-OS v6.31.0 and Stovecoil v0.2.0 releases are independently versioned; the UPM package remains 0.3.0.

---

## v1.19.0 (published 2026-12-07)
Date: 2026-12-07

### Heterogeneous sparse eigensolver execution

- Consolidate CUDA-resident and multi-device sparse Lanczos execution paths while retaining CPU reference behavior and explicit backend selection.
- Add opt-in NPU-backed sparse Lanczos orchestration with bounded workspace and iteration controls, candidate validation, cancellation and failure-safe result publication. Exact CPU-side residual verification remains the correctness gate.
- Include bounded NPU SpMV adapters for supported Qualcomm QNN HTP Windows ARM64 configurations and Linux Ethos-U85 matrix-specialized bundle execution.
- Do not imply that generic CI has physical CUDA, QNN or Ethos-U85 hardware; do not add BRK1/BRK2 opcodes or implicit scheduler hops.

---

## v1.18.0 (published 2026-12-07)
Date: 2026-12-07

### Media transport and codec adapter

- Publish the CPU-only RTP v2 / RTCP transport codec and bounded YKRF/1 fragmentation/reassembly for complete YKMC/MED1 frames.
- Publish the validated media codec adapter contract with explicit memory domains and deterministic capability matching.
- Include the optional NVENC H.264/H.265 encoder for caller-owned CUDA-device NV12/P010 surfaces. It uses bounded synchronous single-frame submission and requires CUDA plus the NVIDIA Video Codec SDK.
- Keep codec-specific RTP payload formats, AV1, D3D11-native input, asynchronous multi-frame submission, SRTP, RTSP and adaptive bitrate control outside this release.

---

## v1.17.0 (published 2026-12-06)
Date: 2026-12-06

Release: [GitHub v1.17.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.17.0) · [Full changelog](https://github.com/rakshas-oss/overhauled/compare/v1.16.0...v1.17.0)

### Math Fabric computational subsystem

- Integrate the CPU-first Math Fabric API into Overhauled as the
  `Overhauled::math_fabric` CMake target and public `math_fabric.h` header.
- Add allocation-free vector addition, subtraction, Hadamard multiplication,
  scalar scaling, dot product, L2 norm, and strided row-major matrix
  multiplication.
- Re-export the existing pairwise multivariate statistics API while retaining
  the original `Overhauled::multivariate_stats` target for compatibility.
- Validate shapes, strides, finite inputs, pointer ranges, output aliasing and numeric
  overflow before writing output buffers. Prepared matrix plans validate once and
  expose bounded tile execution over disjoint output regions.
- Filter only already-created backends using declared operation/type/domain,
  alignment, stride, async, peer and mixed-domain capabilities. Strict preferred
  backend requests fail closed; selection does not predict performance or copy data.
- Add adversarial tests for null non-empty views, non-finite inputs, partial
  overlap, arithmetic and address-range overflow, invalid tile bounds, null
  backend arrays, unavailable capabilities, and strict no-fallback behavior.
- Add an opt-in, CPU-only Math Fabric microbenchmark behind `BUILD_BENCHMARKS=ON`.
  It measures successful kernel calls and bounded rejection paths (NaN, overlap,
  overflow) without invalid memory accesses or timing thresholds. It is diagnostic,
  not a GPU/NPU or end-to-end workload performance claim.
- Keep the CPU implementation synchronous and allocation-free. Do not add broker
  opcodes, wire fields, worker pools, protocol changes or claims of accelerator
  kernel execution.

## v1.16.0 (published 2026-12-05)
Date: 2026-12-05

### Distributed crawler frontier and prepared-work dispatch

- Add the optional bounded `nvlink::crawler::CrawlFrontier` and its `crawl-fabric/1` URL/lease contract: normalized URL admission, atomic batches, deduplication, pending/in-flight/unique ceilings, hostname lease pacing, retries, expiry and fencing.
- Add the TLS 1.3 mTLS HTTP coordinator and optional `crawl_frontier_httpd` service. Client leaf-certificate SHA-256 fingerprints bind requests to one configured tenant and worker ID; request headers do not independently authenticate identity.
- Add `CrawlWorkerDispatchAdapter` for application-supplied prepared work on the existing `ClassWorkerPool`, worker classes, NUMA queues and `WorkerAdmissionBudget`. Heartbeats renew the lease while work is queued or executing.
- Export `crawl_fabric` alongside `broker_service` because the broker target has a public link dependency on the prepared-work adapter; this keeps installed CMake package exports complete on Windows and other consumer platforms.
- Keep the coordinator separate from the broker TCP listener and BRK1/BRK2 framing. No page HTML, crawler request, or YCE1 processor is transferred into or executed by the coordinator.
- Keep the service opt-in with `ENABLE_CRAWL_FRONTIER_HTTP=ON`; it requires Boost.JSON and OpenSSL TLS support. Default broker builds do not require the service dependencies.

### Compatibility and operational limits

- YuKKi-OS remains the only URL-fetch authority and retains URL normalization, DNS validation/pinning, robots policy, HTTP fetching, YCR1 extraction and optional worker-local YCE1 page processing.
- The Overhauled coordinator transfers URL metadata and lease lifecycle only. Its `CrawlWorkerDispatchAdapter` is a separate API for prepared bounded application work; it does not automatically send crawler fetches through `ClassWorkerPool`.
- Coordinator state is in-memory and is lost on restart. Expired leases can be reassigned, so processing is at-least-once; applications must make external side effects idempotent.
- Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities and ordinary broker request paths remain unchanged.
- The v1.16.0 tag and GitHub Release are published and immutable. vcpkg registry, Homebrew formula and Conan remote publication remain separate actions.

---

## v1.15.0 (published 2026-12-04)
Date: 2026-12-04

### Highlights

- Add the Windows/MSVC payload-memory backend using `VirtualAllocExNuma` for node-local arenas and `QueryWorkingSetEx` for per-page physical-node verification.
- Add segmented interleave on Windows using page-aligned 64 KiB stripes allocated across process-visible memory nodes. Every stripe must verify before the exact segmented lease is consumed.
- Add the macOS bounded anonymous `mmap` backend and post-write `mincore` residency snapshot. macOS reports residency only: `prefer` falls back with `node_unavailable`; mandatory `bind`/`interleave` reject.
- Keep allocator construction lazy and scoped to explicit BRK2 field 14 placement on the generic compute handler. Requests without field 14 and WSM1 task/lifecycle traffic do not initialize the arena.
- Port the broker socket layer to native Winsock while preserving frame deadlines and the POSIX implementation.
- Add native Windows/MSVC and macOS CI for broker build, allocator/residency tests and broker-service regression coverage.

### Compatibility and limitations

- BRK2 field 14/field 13, BRK1/BRK2/WSM1/NXR1/MED1 identities and existing no-placement behavior remain unchanged.
- Linux retains `mbind`/`move_pages` verification; Windows uses actual per-page node results; macOS `mincore` is only a point-in-time resident-page snapshot and is not NUMA-node proof or a pinning guarantee.
- NXR1, MED1 and WSM1 typed payload consumers, caller-owned datasets/crawler buffers, WASM linear memory, accelerator staging, GPU VRAM and NPU memory remain outside the broker arena scope.
- Windows/MSVC and macOS native CI passed for the dedicated allocator workflow. This entry prepares v1.15.0 for tagging; the v1.14.0 immutable tag remains unchanged.
- The external vcpkg registry and Homebrew formula remain pinned to the verified 1.6.0 source archive; root vcpkg/Conan metadata does not publish those channels.

---
## v1.14.0 (published 2026-12-04)

### Highlights

- Add bounded, reusable, page-aligned NUMA arenas for explicit BRK2 request field 14 placement on the generic compute payload path.
- Initialize arenas lazily; requests without field 14 keep the original vector-backed path and incur no NUMA arena syscalls or additional payload copy.
- On Linux, apply `MPOL_BIND` or `MPOL_INTERLEAVE` before first touch and query every page in the exact active lease with `move_pages`. Report `honored` only after all pages verify on the requested receiver-local node or eligible interleave set.
- Bound default arena capacity to 4 MiB per node and 16 MiB total. Keep request slots page-exclusive and reuse them only after the RAII lease ends.
- Add adversarial coverage for verified-or-fallback prefer, verified-or-rejected mandatory modes, unsupported typed payload scopes, partial payload byte caps, invalid placement enums, bounded arena reuse, and an opt-in Linux hardware qualification target.

### Platform, scope and compatibility limits

- **Linux:** the verified backend currently covers only the generic BRK2 compute payload. The optional hardware target requires `get_mempolicy`, `mbind` and `move_pages` to be permitted; ordinary portable tests still assert conservative behavior when those capabilities are unavailable.
- **Windows/MSVC:** no allocator-level payload-placement backend with page-residency verification is wired in. `prefer` returns `allocator_unavailable` fallback; mandatory `bind`/`interleave` reject. Processor groups, CPU affinity and NUMA discovery are not proof of payload-page placement.
- **macOS:** no supported allocator-plus-residency verification path is wired in. `prefer` returns fallback; mandatory modes reject. Thread placement and preferred CPU sets are not memory-locality guarantees.
- NXR1, MED1 and WSM1 typed handlers return `unsupported_scope` fallback/rejection because they do not consume the arena buffer. The first implementation leases the whole payload; `max_bytes` smaller than the payload returns `size_limit` fallback/rejection rather than partial placement.
- Caller-owned datasets, crawler buffers, WASM linear memory, accelerator staging, GPU VRAM and NPU memory are outside scope. A residency check is point-in-time and does not prevent later kernel migration.
- BRK2 field 14/field 13, BRK1/BRK2/WSM1/NXR1/MED1 wire identities and the no-directive path remain unchanged.
- This release-preparation entry is ready for the v1.15.0 tag after the exact commit is selected. External package-manager publication remains separate.

---

## v1.13.0 (published 2026-12-04)
Date: 2026-12-04

### Highlights

- Add an opt-in native HTTP ingress for authenticated WASM handoff, using TLS 1.3 mutual certificate authentication and the existing HandoffReceiver state machine.
- Add certificate-to-domain binding by client leaf-certificate SHA-256 fingerprint, pinned to the exact Ed25519 sender issuer, subject and key ID. The HTTP domain header is checked against the certificate mapping and is not used as an authenticator.
- Bound prepare (1 MiB), chunk (6 MiB) and activation (16 KiB) request bodies before body allocation; cap headers, worker/queue admission, requests per connection and socket timeouts. A fixed 32 MiB session charge against a 1 GiB executor budget limits concurrent admitted sessions to 32.
- Add strict typed JSON parsing, reject unknown request fields, and retain the receiver's independent checks for sender signatures, publisher provenance, audience, expiry, replay, artifact digests and runtime policy.
- Add optional CMake feature ENABLE_WASM_HANDOFF_HTTP (OFF by default), requiring ENABLE_WASM_HANDOFF and BUILD_BROKER, Boost.JSON >=1.75 and OpenSSL SSL. The Linux-only wasm_handoff_httpd bootstrap is deliberately unable to activate workloads.
 
### Compatibility and limitations

- Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities are unchanged. The new HTTP adapter is not a TLS wrapper for the ordinary BRK TCP listener and adds no BRK route.
- TLS certificate authentication does not replace signed deployment/publisher envelopes. The client certificate fingerprint is a static configured binding; rotate by provisioning the new fingerprint and signer tuple before removing the old mapping. Do not assume dynamic CRL/OCSP or online revocation behavior not configured by the operator.
- The listener is not a general internet-facing REST API. Bind to loopback/private interfaces behind a trusted network boundary and firewall access.
- The standalone Linux bootstrap has no runtime activation callback and marks Wasmtime unavailable. It cannot activate workloads. The handoff receiver's process-local staging and active-runtime state are not made durable by the HTTP layer; replay journaling alone is not a transactional deployment store.
- Shared-Store Wasmtime embedding remains unsuitable for hostile multi-tenant execution. Use operator-authorized artifacts or a separately isolated runtime process.
- The v1.13.0 GitHub tag and release are published, but no binary assets are manually attached. No external vcpkg registry, Homebrew formula, Conan remote, Debian/RPM repository or other package publication is implied. The immutable tag snapshot retains 1.12.0 in CMakeLists.txt, conanfile.py and vcpkg.json because metadata synchronization landed on main after tag creation; the tag has not been rewritten.

### Release and package boundary

The immutable v1.13.0 tag snapshot retains 1.12.0 in CMakeLists.txt, conanfile.py and vcpkg.json because synchronization merged after the tag was cut; the tag has not been rewritten. Main-branch CMake, Conan and root vcpkg metadata are now staged at 1.14.0 in the unreleased candidate. The separately maintained vcpkg registry and Homebrew formula remain pinned to their verified 1.6.0 source/archive baseline.

---

## v1.12.0 (published 2026-12-01)
Date: 2026-12-01

### Highlights

- Add deadline-aware, non-blocking authenticated WASM handoff activation. Concurrent activation admission returns `activation_busy` rather than waiting behind an active callback.
- Add cooperative callback deadlines to validation and activation; the Wasmtime bridge checks between module compilations and immediately before atomic runtime publication.
- Add an opt-in `WasmWorkerSupervisor` process runner with immediate bounded admission, input/output ceilings, address-space and CPU-time limits, monotonic wall-time enforcement, process-group termination and child reaping.
- Add CPU-only tests for worker IPC, admission saturation, timeout termination, and input/output limits; include the supervisor test in the Wasmtime CTest smoke fixture.

### Compatibility and limitations

- Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities remain unchanged.
- The worker supervisor is a process-isolation primitive, not yet the production Wasmtime worker service. The runtime bridge still compiles in-process until worker-service protocol and atomic activation integration are completed.
- Filesystem/network namespaces, seccomp, UID/GID dropping and Windows Job Object limits are not yet provided. Windows reports the process runner as unsupported.
- Callback deadlines are cooperative; a single blocking C++/Wasmtime call is not forcibly interrupted by the callback API.
- No external vcpkg registry, Homebrew formula, Conan remote, Debian/RPM repository or other package publication is implied.
- The v1.12.0 tag and GitHub Release were published on 2026-12-01. The release has no manually attached binary assets; no external package-manager upload is implied.

### Release and package boundary

CMake, Conan and the root vcpkg manifest were synchronized at 1.12.0 for the published release. The separately maintained vcpkg registry and Homebrew formula remain pinned to their verified 1.6.0 source/archive baseline; external package publication remains separate.

---

## v1.11.2 (published 2026-11-28)
Date: 2026-11-28

### Highlights

- Advance CMake, Conan and root vcpkg project metadata together from 1.11.1 to 1.11.2.
- Refresh versioning, package distribution, publishing and feature documentation to reflect the published v1.11.2 baseline.
- Preserve the vcpkg registry and Homebrew formula at their separately verified 1.6.0 source/archive baseline.

### Compatibility and limitations

- This was a metadata/documentation-only patch. No C++ implementation, public header, dependency, or protocol behavior changed.
- Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities remain unchanged.
- No external vcpkg registry, Homebrew formula, Conan remote, Debian/RPM repository, or other package publication is implied.
- The v1.11.2 tag and GitHub Release were published on 2026-11-28. No binary assets are manually attached; no external package-manager upload is implied.

### Release and package boundary

The release is a source/version publication. CMake, Conan and the root vcpkg manifest are versioned at 1.11.2, while the separately maintained vcpkg registry and Homebrew formula remain pinned to their verified 1.6.0 archive. Any external package update requires exact source checksums and its own downstream validation.

---

## v1.11.1 (published 2026-11-27)
Date: 2026-11-27

### Highlights

- Synchronize the CMake project, Conan recipe and root vcpkg manifest metadata on 1.11.1.
- Subsequent README audience and package-boundary wording changes on main were documentation-only and are not a runtime feature of the v1.11.1 tag.

### Compatibility and limitations

- This is a metadata/documentation-only patch; no C++ implementation, public header, dependency or protocol change is included.
- Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities remain unchanged.
- The external vcpkg registry and Homebrew formula remain pinned to the verified 1.6.0 source archive. No Conan remote upload, registry update or Homebrew publication is implied.
- The v1.11.1 GitHub Release has no attached binary assets.

---

## v1.11.0 (published 2026-11-26)
Date: 2026-11-26

### Highlights

- Add the standalone C++17 multivariate_stats library and Overhauled::multivariate_stats CMake target with the public multivariate_stats.h header.
- Compute online pairwise covariance and Pearson correlation for up to 32 dimensions using fixed-size accumulator state.
- Preserve missing observations through pairwise deletion and expose per-pair sample counts; missing values are not converted to zero.
- Support independent worker/NUMA shard accumulators and controlled merges without a shared hot lock.
- Reject invalid dimensions, masks, non-finite present values and overflow without partial mutation.

### Compatibility and limitations

- The component accepts normalized numeric observations only; it does not ingest sockets, parse raw crawler data, authenticate sources or add a broker protocol operation.
- Pair counts can differ between matrix cells and must be considered by consumers.
- The library is CPU-only. No GPU/NPU dispatch, automatic YuKKi-OS integration or performance improvement is claimed.
- Existing BRK1/BRK2/WSM1/NXR1/MED1 protocol identities are unchanged.

### Release metadata and validation

CMake, Conan and the root vcpkg manifest were advanced to 1.11.0 for the published GitHub Release. The v1.11.0 tag and GitHub Release were published on 2026-11-26; the release record has no attached binary assets. The published vcpkg registry port and Homebrew formula remain pinned to the verified 1.6.0 source archive. No Conan remote upload or external registry publication is claimed.

---

## v1.10.0 (published 2026-11-26)
Date: 2026-11-26

### Highlights

- Add the standalone C++17 `crawler_metrics` library and `Overhauled::crawler_metrics` target with an installed public header.
- Aggregate normalized page observations: status success/failure, document bytes, link totals, fetch/extraction duration statistics and bounded histogram percentile upper bounds.
- Support per-worker/per-NUMA-shard accumulators with barrier-based merging and fixed memory use.
- Reject counter overflow and self-merge without mutating accumulator state.
- Pair with the YuKKi-OS v6.21.0 WASM Crawler Fabric by mapping its page-level numeric output into `PageObservation` on the caller side.

### Compatibility and limitations

- The metrics library is CPU-only, accepts normalized numeric observations and contains no crawler networking or HTML parsing.
- No BRK1/BRK2 message or broker listener route is added. The accumulator is not automatically wired to YuKKi-OS.
- Raw HTML is not passed into Overhauled; no GPU/NPU crawler acceleration or measured throughput improvement is claimed.
- P50/P95/P99 values are upper bounds from fixed log2 buckets, not exact quantiles.
- Existing BRK1/BRK2/WSM1/NXR1/MED1 protocol identities are unchanged.

### Release metadata and validation

CMake, Conan and the root vcpkg manifest were advanced to 1.10.0 for the published GitHub Release. The external vcpkg registry and Homebrew formula remain pinned to the last verified immutable source/archive baseline (1.6.0); no 1.10.0 external registry, formula or Conan remote publication is implied.

---

## v1.9.0 (published 2026-11-26)
Date: 2026-11-26

### Highlights

- Bound broker client sessions to a hard ceiling of 1,024 and expose `--max-clients`; each admitted session still owns one blocking I/O thread.
- Add a configurable IPv4 listener address and `--require-mtls-proxy`, which rejects non-loopback bind addresses to keep the plaintext broker listener behind a local TLS terminator.
- Provide an stunnel mTLS 1.3 client/server profile with peer-certificate verification, server-chain/hostname checks and loopback forwarding.
- Add optional append-only ReplayGuard journaling; accepted nonces are fsync'd before success and recovered across a single-process restart. The journal has a 64 MiB cap and fails closed on corruption or persistence errors.
- Implement platform-specific journal file I/O and add tests for listener limits, strict binding and replay after restart.

### Compatibility, security and limitations

- Preserve BRK1/BRK2, WSM1, NXR1 and MED1 wire identities; no framing change is introduced.
- TLS is terminated by the documented sidecar; there is no native TLS broker listener in this release.
- The transport certificate is not yet bound to the signed deployment-sender identity.
- The optional journal persists accepted nonces only. Prepared artifact bytes, active-release metadata and runtime state remain process-local; multi-process/restart-safe deployment still needs a transactional staging and activation store.
- Socket I/O remains thread-per-client with an enforced 1,024-session ceiling, not the planned fixed event-driven I/O worker pool.
- Untrusted stream access remains separate from executable-artifact publisher authorization and retains its own resource limits.

### Release metadata

CMake, Conan and the root vcpkg manifest advanced to 1.9.0. The v1.9.0 tag and GitHub Release were published on 2026-11-26. The external vcpkg registry and Homebrew formula remain pinned to the last verified source/archive baseline until exact 1.9.0 source checksums and registry updates are completed; GitHub Release publication does not imply external package uploads.

---

## v1.8.0 (published 2026-11-24)
Date: 2026-11-23

### Highlights

- Honor an explicit BRK2 `device_preference=gpu` for bounded workloads even when the payload is below the automatic GPU offload threshold.
- Keep automatic threshold-based GPU selection unchanged when no explicit GPU preference is supplied.
- Preserve forced-CPU, exact-CPU/verification-sensitive policy and real GPU availability as higher-priority constraints; report the backend actually selected rather than treating the preference as proof of acceleration.
- Keep CPU fallback authoritative when the requested GPU is unavailable.

### Compatibility and validation

- No BRK1/BRK2 wire-format change; this clarifies and enforces existing BRK2 field 10 semantics.
- Validate both available-GPU dispatch for sub-threshold payloads and CPU selection when no GPU is available.
- CUDA/NVLink hardware validation remains opt-in and requires a capable runner; ordinary CPU CI does not claim hardware coverage.

### Release metadata

CMake, Conan and the root vcpkg manifest were advanced to 1.8.0. The 1.8.0 Git tag and GitHub Release were published on 2026-11-24. The vcpkg registry port and Homebrew formula remain on their last verified source/archive baseline until exact source checksums are computed and those registries are updated; GitHub Release publication does not itself prove external package publication.

---

## v1.7.0 (published 2026-11-22)
Date: 2026-11-22

### Highlights

- Complete the opt-in authenticated-WASM receiver state machine: separate deployment sender and artifact publisher trust, expiry/nonce/replay checks, signed prepare decisions and activation receipts.
- Bound concurrent preparations, total staged bytes, module/chunk sizes, global/per-sender message rates and global/per-sender ingress-byte rates.
- Add a Wasmtime runtime bridge that compiles the verified staged module set and publishes it only through the configured atomic activation callback. Failed preparation or activation preserves the previous active release.
- Keep untrusted NXR1, MED1 and media/stream-relay data paths available without WASM publisher authorization, under independent stream and gateway resource/rate/backpressure limits.

### Compatibility and security boundary

- Existing BRK1/BRK2, WSM1, NXR1 and MED1 framing identities remain unchanged; executable handoff is a separate application protocol.
- The receiver is a library API, not a handler on the ordinary BRK1/BRK2 TCP listener.
- A production caller must provide an authenticated protected transport (mTLS 1.3 or equivalent), bind transport identity to the signed deployment sender, and provide durable replay/staging for restart-safe deployment semantics.
- The current shared-Store Wasmtime embedding is not a multi-tenant sandbox.
- Application-level rate/byte limits do not replace upstream controls against volumetric DDoS.

### Release metadata and validation

The 1.7.0 Git tag and GitHub Release were published on 2026-11-22. External package-manager registry publication is separate and is not implied by the GitHub Release.

---
## v1.6.0 (published 2026-11-22)
Date: 2026-11-22

### Highlights

- **Authenticated-WASM receiver primitives:** add opt-in OpenSSL EVP Ed25519 signature verification over caller-supplied RFC 8785 canonical bytes, with out-of-band trust entries bound to issuer, subject and audience.
- **Artifact integrity:** add SHA-256 helpers, bounded process-local replay protection, sequential bounded chunk staging, per-chunk digest validation and final artifact digest verification.
- **Independent build options:** `ENABLE_WASM_HANDOFF=ON` enables the new receiver primitives and requires OpenSSL Crypto 1.1.1 or newer. `ENABLE_WASM_RUNTIME` remains an independent optional Wasmtime feature; the default build remains unchanged.
- **Wasmtime v51 correction:** carry forward the C API and linker-validation fixes previously documented in the v1.5.1 patch candidate.

### Explicit implementation boundary

This published release does not provide a network-facing authenticated BRK2 handoff handler. It does not establish mTLS or authenticated peer identity, decode and canonicalize the full handoff schema, verify artifact publisher provenance, persist replay state across processes, issue signed prepare decisions or execution receipts, select/admit a runtime backend, or activate a release. Do not advertise the receiver as a deployable authenticated handoff service.

The verifier expects RFC 8785 canonical bytes from its caller. Replay protection is process-local. The Wasmtime embedding continues to use a shared Store/resource domain and is not a complete tenant sandbox.

### Validation and follow-up verification

The GitHub release tag `1.6.0` points to commit
`326609fa7ad7a21b3fe62a8c29743b0a40eac57d`. On candidate commit
`4bcba05c6381bff6cd0fb9c8ec28495944ba003a`, the seven reported release PR
workflow runs completed successfully: package consumer smoke, native CI,
Wasmtime v51 compile/runtime, paired YuKKi-OS interoperability, BRK2 C++
protocol tests, ASan/UBSan, Ethos-U85 Linux build, and mixed-class saturation
validation. The mixed-class A/B benchmark job itself was skipped.

**Post-publication test gap:** the original release workflows did not configure
`ENABLE_WASM_HANDOFF=ON`, so they did not execute the optional receiver test
target. A dedicated OpenSSL-enabled CMake/CTest lane is being added to the
primary CI workflow. Its result must be green before claiming the optional
handoff primitives passed feature-specific validation. The GitHub release is
already published; this follow-up does not retroactively change the original
release CI record.

---

## v1.5.1 (patch release candidate; tag pending)
Date: 2026-11-21

### Highlights

- **Wasmtime v51 C API build correction:** replace unavailable `wasm_message_new_empty` / `wasm_message_delete` calls with the supported `wasm_name_t` buffer lifecycle and remove invalid deletion of an immediate scalar `wasmtime_val_t`.
- **Linker validation test correction:** Wasmtime validates import signatures while registering the consumer module, so incompatible imports are now asserted to fail at registration rather than instantiation.
- **Release scope:** no BRK1/BRK2/WSM1 wire changes and no change to the default build with `ENABLE_WASM_RUNTIME=OFF`.

### Validation

- The published v1.5.0 tag was created before the correction and its Wasmtime-enabled build failed with the unavailable C API symbols.
- The correction and release-metadata update are merged on main. On merge commit `bacb67ec5918697ffabd0e533b1c403f85105a1a`, all 8 reported GitHub Actions checks passed: paired repository release gate, Wasmtime v51 compile/runtime composition, BRK2 codec/mutation, paired YuKKi-OS interoperability, ASan/UBSan validation, and Ubuntu/Windows installed CMake package consumers.
- The Windows check is package-consumer validation, not native Windows/MSVC runtime support. The Wasmtime lane validates the documented Linux x86_64 v51.0.0 target.
- v1.5.1 remains a candidate until the exact intended release/tag commit and release assets are verified. Do not describe it as published before that verification.

---

## v1.5.0 (published 2026-11-21)
Date: 2026-11-21

### Highlights

- **Optional native Wasmtime runtime composition:** compile core-Wasm modules and register them in a linker under module namespaces; dependent modules resolve imports at instantiation. This is runtime composition, not static binary merging.
- **Retained instances and initial invocation API:** expose a narrow `() -> i32` export call with explicit error handling for missing exports, traps and incompatible results.
- **Cross-module test fixture:** provider/consumer modules exercise import resolution and verify the returned value. The Wasmtime-enabled CI lane must pass before release.

### Security and compatibility boundary

- `ENABLE_WASM_RUNTIME` is opt-in; the default native build remains unchanged.
- Registered modules and instances share one Wasmtime Store and resource domain. This is not per-module or tenant isolation.
- Fuel metering, epoch interruption, WASI capability grants, artifact signing, cache eviction and task-level instance teardown are not yet complete. Do not expose this initial embedding as a complete untrusted-workload sandbox.
- Existing BRK1/BRK2/WSM1 envelope identities are unchanged.

### Release gate

Require default native CI, the pinned Wasmtime-enabled compile/runtime test, sanitizer, package-consumer and paired YuKKi interoperability checks on the exact release candidate. Do not tag or publish until all required checks pass.

---

## v1.4.0 (release candidate; tag pending)
Date: 2026-11-21

### Highlights

- **BRK2 locality-placement codec:** add bounded nested-TLV decoding for request field 14 and response field 13, including extension-version, scope, mode, conditional NUMA-node, payload-size, duplicate-field, unknown-critical-field, and criticality/mode validation.
- **Compatibility semantics:** `prefer` remains non-critical for older peers; `bind` and `interleave` are critical and cannot be silently ignored.
- **Placement outcome semantics:** an absent response result means unknown/not applied, not success.

### Explicit implementation boundary

This release adds protocol codec support only. It does not add a broker-owned payload allocator, apply or verify physical memory placement, or claim NUMA-local allocation. The field-14/field-13 contract is limited to the broker-owned request-payload copy; WASM linear memory, datasets, accelerator staging, GPU VRAM and NPU memory remain out of scope.

### Compatibility and release gate

- Existing BRK1/BRK2/WSM1 envelope identities remain unchanged; the new BRK2 fields are additive and versioned.
- Require full broker CI, BRK2 C++ protocol tests, sanitizer checks, package-consumer smoke tests and live YuKKi-OS interoperability before release approval.
- Do not tag or publish v1.4.0 until the release PR is reviewed, all required checks pass, and the exact source archive checksums are generated.

---

## v1.3.0 (published 2026-11-21)
Date: 2026-11-21

### Highlights

- **Hierarchical worker topology:** added validated machine-cpuset -> NUMA ->
  LLC/CPU-group placement domains. Child sets remain inside their parents,
  sibling groups are disjoint, and the topology must cover the process-allowed
  CPU set without broadening it.
- **Dynamic CPU affinity masks:** Linux placement supports CPU IDs beyond the
  legacy `CPU_SETSIZE` boundary, with bounded cpulist parsing and topology
  limits.
- **Per-class CPU-group queues:** each worker class has ordered CPU-group
  leaf queues. Workers prefer their home group, steal within sibling groups
  next, and consider remote NUMA domains last. Stealing remains class-preserving.
- **Bounded large-host worker capacity:** explicit sizing supports up to
  16,384 total workers and 4,096 elastic workers. Automatic sizing targets
  physical cores and is capped at 4,096.
- **Admission and scheduler contention:** worker admission uses atomic
  bounded reservations; queue locks and wakeups are isolated by worker class
  and CPU group.
- **Reproducible measurement:** follow-up PRs add repeatable throughput A/B,
  pipelined mixed-class saturation, measurement-quality controls and
  fixed-total worker-budget sweeps.

### Compatibility and release boundary

- The work builds on published v1.2.0 worker classes, deadlines, budgets,
  NUMA placement and BRK2 worker telemetry. It does not change BRK1/BRK2/WSM1
  envelope identities or add CPU-group IDs to the wire protocol.
- CPU-group placement and worker stealing are internal broker scheduling
  details. Preferred NUMA and affinity hints cannot widen the broker's
  process-allowed CPU set.
- The v1.3.0 release was published after topology,
  scheduler, BRK2, sanitizer, package-consumer and cross-repository CI gates
  pass and the release commit is approved.
- The vcpkg archive SHA512 and Homebrew archive URL/SHA256 must be generated
  from the exact final v1.3.0 release archive. External registries are
  submitted and verified separately.

---

## v1.2.0 (published 2026-11-20)
Date: 2026-11-19

### Highlights

- **YuKKi-aware broker worker fabric:** adds Control, RealtimeSpatial,
  Throughput, ExactCpu and Inference queues with reserved worker pools.
- **Deadline-aware spatial scheduling:** RealtimeSpatial uses earliest-deadline
  first ordering for deadline-bearing requests, with stable admission-order
  tie breaking; expired queued work is not started and late results are not
  reported as success.
- **Admission and memory protection:** process-wide outstanding-request and
  in-flight memory budgets retain reservations through execution completion,
  including client disconnects.
- **Linux NUMA placement:** discovers node CPU sets, intersects them with the
  process-allowed CPU mask, and reports NUMA placement only after successful
  worker-thread affinity application.
- **BRK2 worker metadata:** optional request fields 11–13 carry class, logical
  spatial affinity and preferred NUMA node; optional response fields 8–12
  report class, queue wait, service time, worker ID and applied NUMA node.
- **Benchmark and operations guidance:** adds class/affinity/NUMA/deadline
  benchmark controls and operational guidance for mixed-class saturation,
  deadlines and resource budgets.

### Compatibility and release boundary

- BRK1, BRK2 and WSM1 envelope identities and existing required fields remain
  unchanged. New BRK2 request fields are optional/non-critical and response
  telemetry is optional.
- BRK1 and legacy BRK2 requests retain the Throughput queue and legacy backend
  selection semantics.
- NUMA affinity is implemented for Linux and may be unavailable in restricted
  environments. Deadlines are not native-code preemption or hard real-time
  guarantees.
- CMake, Conan and vcpkg repository metadata were aligned to 1.2.0. The
  v1.2.0 GitHub tag and release were published on 2026-11-20. External
  package-manager submissions must still be verified independently.

---

# Release Notes

Repository: rakshas-oss/overhauled

## v1.1.5 (release candidate; tag pending)
Date: 2026-11-18

### Highlights

- **Dataset benchmark input hardening**: validates manifest root type, dataset
  and profile object/ID shape, duplicate IDs, uint64 sequence/timestamp bounds,
  sampling controls, dataset file containment and documented size ceilings.
- **BRK2 response telemetry validation**: validates envelope/schema, request
  and task correlation, status, backend identity and selected-GPU consistency.
  Benchmark output reports actual backend counts, selected GPU IDs and CPU
  fallback counts; requested preferences are not treated as execution proof.
- **Cross-repository benchmark bridge**: documented YuKKi-OS browser spatial
  WASM measurements as local Node execution plus an optional direct BRK2
  inference leg using host-prepared numeric records. This is separate from
  WSM1 guest task/lifecycle execution and does not send Wasm modules to broker.
- **Architecture diagrams and ownership boundaries**: added full-colour SVG
  and terminal diagrams clarifying the broker, host runtime, NUMA and
  accelerator responsibility split.

### Compatibility and release boundary

- The work since v1.1.4 is benchmark/tooling, validation, tests and
  documentation. It does not intentionally change broker runtime dispatch,
  public C++ APIs, or BRK1/BRK2/WSM1 wire layouts.
- CMake, Conan and the root vcpkg manifest are aligned to 1.1.5. The vcpkg
  portfile checksum and Homebrew URL/SHA-256 must be refreshed from the exact
  final release archive before registry submission.
- v1.1.5 is a candidate only. Do not create its tag or describe package
  registries as updated until the release commit and each registry submission
  have been verified.

---

## v1.1.4 (published 2026-11-18)
Date: 2026-11-18

### Highlights

- **Architecture heuristic audit**: Documented the actual backend-selection
  order, the distinction between BRK2 preferences and proven execution, the
  CPU safety rules, fallback-safety requirements, and the default GPU
  offload/backlog thresholds.
- **Topology interpretation**: Clarified that the detector's 100/90/10
  peer-link values are relative placement hints derived from CUDA peer
  attributes, not measured bandwidth or portable latency guarantees.
- **NPU execution boundary**: Aligned the interface comments and operations
  guidance with the CPU-emulated conformance executor and optional Linux
  Ethos-U DRM implementation. A service enable flag alone does not create an
  executor; simulator results are not hardware performance evidence.
- **WASM host/broker boundary**: Preserved the documented rule that YuKKi-OS
  compiles, links, instantiates and composes Wasm programs, while Overhauled
  accepts host-mediated task data and module lifecycle metadata.
- **Step-by-step operations guide**: Added a measured heuristic-verification
  sequence for CPU, GPU and NPU configurations, including fallback-safe and
  fallback-unsafe checks.

### Compatibility and release boundary

- This was a documentation and release-metadata maintenance release. No
  BRK1/BRK2 or WSM1 wire format, public C++ API, or broker runtime behavior was
  intentionally changed.
- The v1.1.4 GitHub release was published on 2026-11-18. External package-
  manager registry submissions are separate and must be verified independently.
- The current v1.1.5 candidate builds on that published baseline with benchmark
  input and BRK2 response-validation hardening.

---

## v1.1.3
Date: 2026-11-18

### Highlights

- **Release metadata alignment**: Synchronized the CMake project version, Conan recipe, vcpkg manifest, README release badge, and deployment instructions at 1.1.3.
- **Documentation maintenance**: Corrected stale release and publishing guidance so downstream packagers can distinguish repository metadata from packages that have actually been submitted or published.
- **Compatibility**: No BRK1/BRK2 wire-format, public API, or runtime behavior changes are introduced by this maintenance release.

### Upgrade notes

- Source builds identify the project as 1.1.3 through CMake package metadata and CPack package versioning.
- Rebuild downstream packages from the v1.1.3 source tag after it is created; do not assume that package-manager registries have been updated by this repository change.
- The Homebrew formula checksum must be regenerated from the final v1.1.3 release archive before publishing the formula update.

---

## v1.1.2
Date: 2026-11-13

### Highlights

- **BRK2 parser hardening**: Added O(1) TLV duplicate detection and enforced the shared 4,096-field limit.
- **Broker client tracking**: Added O(1) active-client ID collision checks alongside the bounded source LRU.
- **Placement concurrency**: Reduced affinity-lock scope so queue-depth callbacks run outside the affinity mutex.
- **Adversarial benchmark accuracy**: Correlated response latency by BRK2 request ID and removed synthetic fallback measurements.
- **Protocol boundary coverage**: Added conformance tests for the BRK2 field-count ceiling.

---

## v1.0.0 (Historical)
Date: 2026-10-11

This release formalizes the project as a stable, production-facing GPU placement and broker interoperability library. It consolidates the public contract, expands the documentation set, and makes the CPU-only and GPU-capable operational modes clearer for both development and production users.

Highlights

- Stable placement policy: NVLink-aware home-GPU affinity, peer-aware rebalancing, and deterministic fallback behavior.
- Broker interoperability: BRK1/v1 protocol is the supported external contract for request/response dispatch and service integration.
- CPU-only compatibility: the broker service can run without CUDA for smoke tests, CI, and non-GPU environments.
- Packaging readiness: Conan, vcpkg, and Homebrew guidance is aligned with the release version and publish flow.
- Documentation refresh: installation, API usage, deployment, operations, protocol, and benchmarking references are aligned to the v1.0 release.

Notable changes

- README.md refreshed as a v1.0 overview with quick-start guidance and release-oriented documentation links.
- docs/LIBRARY.md updated with the stable public API model and the current broker and placement flow.
- docs/PUBLISHING.md updated to use version 1.0.0 package metadata and release checklists.
- DEPLOYMENT_GUIDE.md updated to reference the v1.0 operational model and CPU/GPU build modes.
- The broker protocol and execution boundary are documented as the default supported integration contract for external systems.

Upgrade notes

- v1.0 follows the stable public API surface used by the placement library and broker service; it is the recommended baseline for new integrations.
- Users migrating from earlier v0.3 docs or examples should treat the BRK1/v1 contract as the canonical interface and use the current release notes and docs as the source of truth.
- For packaging, update any downstream version references to 1.0.0 before publishing or tagging a release build.

How to get the release

- From source:

```bash
git clone https://github.com/rakshas-oss/overhauled.git
cd overhauled
git fetch --tags origin
git checkout v1
```

- Package managers: see packaging/README.md and docs/PUBLISHING.md for current packaging guidance.

Acknowledgements

Thanks to all contributors, operators, and benchmark participants who helped stabilize the v1.0 release. If you have questions, open an issue or use the repository discussion and operations guides.
