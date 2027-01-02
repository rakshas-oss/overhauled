# Overhauled v1.22.0 — experimental Rust core

> **Plain-language guide:** Think of the broker as the desk that receives work and assigns it to an appropriate processor. The glossary explains the CPU, GPU, NPU, memory placement, numerical calculations and named accelerator interfaces, without assuming a device is available. See the [glossary of abbreviations and terms](docs/GLOSSARY.md).

> **Broker-side execution and placement for heterogeneous systems.**
>
> Overhauled is a computational and broker-execution runtime with a C++17 default and an experimental Rust portable core. It combines a heterogeneous Math Fabric execution contract and central processing unit (CPU) reference calculations with bounded worker scheduling and supervised WebAssembly (WASM) integration. Optional graphics processing units (GPUs) and neural processing units (NPUs) can perform supported workloads. Accelerator adapters retain their own memory and queue rules; CPU-only hosts remain supported.

> **Latest release:** [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) · Published 2026-12-26 UTC · source commit [`ae105ffe9455`](https://github.com/rakshas-oss/overhauled/commit/ae105ffe94553cb239c0b3da108550ad0cc47ea8). GitHub provides generated source archives; no manually attached binary assets were listed at verification. Conan, vcpkg registry, Homebrew and other package-manager publication remain separate.
>
> **Rust migration:** v1.22.0 contains [PR #176](https://github.com/rakshas-oss/overhauled/pull/176), merged on 2026-12-26 UTC. Initially published as a prerelease and subsequently promoted to Latest without changing the source tag, it retains the C++ default and experimental opt-in Rust runtime. The [migration guide](docs/RUST_MIGRATION.md) describes the implementation, test evidence and remaining work.
>
> **Release scope:** [v1.22.0 qualification boundaries](docs/VERSIONING.md#v1220-rust-migration-preview). Previous release [v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) retains the [pinned authenticated numerical worker reference](docs/VERSIONING.md#v1210-published-scope). Use immutable tags; the earlier [release/v1.20.0](https://github.com/rakshas-oss/overhauled/tree/release/v1.20.0) maintenance branch remains separate.
>
> **Paired releases:** [YuKKi-OS v6.32.0](https://github.com/rakshas-oss/YuKKi-OS/releases/tag/v6.32.0) owns workload coordination and context-aware scheduling; [Stovecoil v0.2.0](https://github.com/rakshas-oss/Stovecoil/releases/tag/v0.2.0) handles independent evidence intake.


[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-blue)](#)
[![Latest release](https://img.shields.io/badge/Latest-v1.22.0-blue)](docs/VERSIONING.md)
[![Rust preview](https://img.shields.io/badge/Rust%20preview-v1.22.0-orange)](docs/RUST_MIGRATION.md)
[![Broker](https://img.shields.io/badge/Protocol-BRK1%2FBRK2-orange)](#)

> **Efficiency snapshot · simulation:** On a 4×A100 workload (1 MB, 8 clients, 200 tasks), NVLink-aware placement reached **87.3 ops/s** vs **58.4 ops/s** for round-robin (**+49.5% throughput**). At equal average system power, that models **33.1% less energy per completed operation**—not measured power or OPEX savings. [Benchmark details](docs/BENCHMARK_RESULTS.md).


## Related Rakshas-OSS projects

- [YuKKi-OS](https://github.com/rakshas-oss/YuKKi-OS) — distributed workload coordination, context-aware scheduling and host-side execution; connects to the broker through explicitly configured compatible interfaces.
- [Stovecoil](https://github.com/rakshas-oss/Stovecoil) — independent, authorization-controlled security assessment and evidence intake; observations do not control broker execution.
- [Kovert](https://github.com/rakshas-oss/Kovert) — hardware topology and provenance research blueprint; potential research companion, not an implemented hardware backend.

Each project has its own releases, license and qualification boundaries. Links describe roles and documented integration surfaces, not automatic runtime dependencies.

## Start here: guided setup

From this repository's checkout, with Python 3.8+ and the existing build tools installed:

```sh
python3 scripts/setup.py               # recommended local build
python3 scripts/setup.py --advanced    # smart, host-aware option polls
python3 scripts/setup.py --dry-run     # preview without building
```

On Windows use `py -3` or `python`. The setup does not start services or change runtime security policy. [Setup and advanced profiles](docs/SETUP.md) · use `--list` for scriptable profile names. Native build and deployment instructions remain supported.

## v1.22.0 Rust migration preview

The C++ implementation remains the default. On native Linux static builds with the broker enabled, the dependency-free Rust core can be enabled for BRK1/BRK2 request decoding, bounded broker admission, host vector math, NXR1 framing, pairwise statistics, CSR validation, CPU Lanczos orchestration and projected eigensolving, NUMA-aware worker-domain selection, MED1/YKRF framing and RTP decoding. Native extended-precision dot and SpMV callbacks, hardware backends, C++ response encoding, worker threads, queue ownership, memory placement and WASM supervision remain in their existing implementations.

To evaluate the opt-in path from a native Linux checkout with Rust/Cargo installed:

```sh
cmake -S . -B build-rust -DCMAKE_BUILD_TYPE=Release -DENABLE_CUDA=OFF \
  -DBUILD_TESTING=ON -DENABLE_RUST_CORE_PARITY=ON \
  -DENABLE_RUST_BROKER_DECODER=ON -DENABLE_RUST_PORTABLE_RUNTIME=ON
cmake --build build-rust --parallel
ctest --test-dir build-rust --output-on-failure
```

The ordinary CMake build does not require Cargo. Windows and macOS standalone Rust tests do not imply an operational C++/Rust bridge on those platforms. [Migration guide and parity gates](docs/RUST_MIGRATION.md) · [Release notes](docs/RELEASE_NOTES.md).

## v1.20.0 published scope

The v1.20.0 release includes the YCSR1 CPU Lanczos benchmark from the superseded, untagged 1.19.1 patch candidate; opt-in SYCL/DPC++ backend and YuKKi-OS placement hints ([#158](https://github.com/rakshas-oss/overhauled/pull/158), [#159](https://github.com/rakshas-oss/overhauled/pull/159), [#160](https://github.com/rakshas-oss/overhauled/pull/160)); optional WasmEdge runtime ([#161](https://github.com/rakshas-oss/overhauled/pull/161)); and shared Chaos runtime telemetry contracts/adapters ([#163](https://github.com/rakshas-oss/overhauled/pull/163), [#165](https://github.com/rakshas-oss/overhauled/pull/165)). The Unity package `com.rakshas.overhauled` 0.3.0 ([#167](https://github.com/rakshas-oss/overhauled/pull/167)) adds the native CPU Math Fabric bridge, Unity Job System integration, and optional bounded SYCL device-USM simulation sessions with explicit buffer transfers and completion tickets. This is not automatic accelerator selection, Unity graphics-resource sharing, or proof of hardware or Unity Editor/player qualification. Existing CPU defaults, broker policy and protocol identities remain unchanged.

The v1.20.0 tag aligns CMake, Conan and root vcpkg at 1.20.0; the v1.21.0 tag aligns them at 1.21.0; the independent vcpkg registry/Homebrew 1.6.0 archive baseline is unchanged. See [release notes](docs/RELEASE_NOTES.md) and [versioning](docs/VERSIONING.md).

## v1.19.0 heterogeneous sparse eigensolver release (published 2026-12-07 UTC)

The published v1.19.0 release consolidates the heterogeneous sparse-eigensolver
work across CUDA and supported NPU backends:

- **CUDA-resident and multi-GPU sparse Lanczos:** bounded sparse execution with
  explicit backend selection and CPU reference behavior retained.
- **NPU-backed sparse Lanczos:** complete opt-in solve orchestration with
  bounded workspace and iteration controls, cancellation, failure-safe result
  publication and exact CPU residual verification of returned Ritz candidates.
- **Qualcomm QNN HTP:** platform-gated sparse SpMV adapter for supported
  Windows ARM64 configurations.
- **Arm Ethos-U85:** Linux matrix-bound sparse SpMV bundle execution; this is
  not a general-purpose arbitrary graph compiler or a complete standalone
  on-device Lanczos runtime.

Accelerator availability remains platform- and hardware-dependent. CPU-only CI
does not establish physical accelerator qualification. The release preserves
existing BRK1/BRK2 identities and broker defaults. See [NPU sparse Lanczos](docs/NPU_SPARSE_LANCZOS.md)
and [versioning](docs/VERSIONING.md).

## v1.17.0 Math Fabric computational subsystem (published 2026-12-06 UTC)

The merged Math Fabric integration adds a direct in-process API and an explicit
capability-described backend seam:

- **CPU reference kernels:** allocation-free vector add/subtract/Hadamard,
  scaling, dot product, L2 norm and strided row-major matrix multiplication.
- **Prepared tile execution:** validate a `MatmulPlan` once, then let callers
  submit disjoint output `MatrixTile` regions to the existing worker pool.
- **Heterogeneous contract:** backend descriptors expose operation, scalar,
  memory-domain, alignment, stride, async, peer-memory and mixed-domain support.
  Selection does not copy or migrate buffers and can enforce strict no-fallback.
- **Adversarial validation and benchmark:** cover malformed views, non-finite
  values, overlap, arithmetic overflow, invalid tiles and missing capabilities.
  An opt-in standalone CPU microbenchmark is built only with
  `BUILD_BENCHMARKS=ON`.

The optional DPC++/SYCL runtime adapter now provides vendor-neutral SYCL GPU
discovery, context-local device USM buffers and an FP64 vector-add execution
slice. It is disabled by default and does not replace native CUDA or independent
QNN/Ethos-U85 adapters. The first device test validates actual SYCL execution
when a compatible GPU is available; CSR SpMV and YuKKi-OS placement integration
remain follow-up work.

Enable the optional adapter with a DPC++ toolchain using
`cmake -S . -B build-sycl -DENABLE_SYCL=ON -DENABLE_CUDA=OFF -DBUILD_TESTING=ON`;
then build and run `sycl_backend_test`. See
[the Math Fabric SYCL guide](docs/MATH_FABRIC.md#optional-sycl-runtime-adapter)
for its device and memory requirements.

The Math Fabric backend contract now reserves a distinct **SYCL** backend
identity for architecture-agnostic heterogeneous execution. SYCL does not
replace CUDA or the independent QNN/Ethos-U85 adapters. This is contract and
selection coverage only; it does not claim a compiled SYCL runtime adapter or
physical device support. YuKKi-OS remains responsible for topology- and
workload-aware placement hints, while Overhauled validates capabilities and
executes locally. See [the SYCL integration boundary](docs/MATH_FABRIC.md#architecture-neutral-sycl-integration-boundary).

The CPU kernels are a synchronous host reference path. The v1.17.0 release established the CPU API and capability-described adapter seam; subsequent merged work adds opt-in CUDA sparse Lanczos and a bounded NPU SpMV execution contract with a Qualcomm QNN HTP adapter. These additions do not add a broker opcode, protocol field, hidden scheduler, worker pool or copy-first data path. See [Math Fabric](docs/MATH_FABRIC.md), [NPU sparse Lanczos](docs/NPU_SPARSE_LANCZOS.md) and [versioning](docs/VERSIONING.md).

For the exact division between YuKKi-OS's NUMA-aware crawler, production
network-asset WASM HTTP crawler and Chaos Crawler—and the limits of
Overhauled's crawl-frontier and numerical roles—see [YuKKi crawler
interoperability](docs/YUKKI_CRAWLER_INTEROPERABILITY.md).
## v1.18.0 media transport and codec adapter (published 2026-12-07 UTC)

The published v1.18.0 release includes the standalone CPU-only
`Overhauled::media_transport` codec for RTP v2 packets, YKRF/1 media-frame
fragments and compound RTCP sender reports. It is wire-compatible with the
matching YuKKi-OS v6.29.0 RTP envelope.

YKRF/1 is a project-specific dynamic-payload envelope for complete YKMC/MED1
frames. It does not claim codec-specific H.264, H.265, Opus or AV1 RTP
packetization. SRTP, RTSP, feedback-driven congestion control and HLS/DASH/CMAF
muxing are not included. The codec is opt-in and does not add a broker opcode or scheduler hop. The
separate `Overhauled::media_codec_adapter` target defines validated video
surface and encoder-backend contracts with deterministic capability matching.
An optional `ENABLE_NVENC=ON` backend supports H.264/H.265 encoding from
caller-owned CUDA-device NV12/P010 surfaces; it uses bounded synchronous
single-frame submission and copies the encoded access unit to host output
storage without staging the input frame through host memory. It requires the
CUDA toolkit/driver and NVIDIA Video Codec SDK. AV1, D3D11-native input,
asynchronous multi-frame submission and codec-specific RTP packetizers remain
out of scope. See [media transport](docs/MEDIA_TRANSPORT.md),
[codec adapter](docs/MEDIA_CODEC_ADAPTER.md) and [NVENC backend](docs/NVENC_BACKEND.md).
## v1.16.0 distributed crawler coordination release

The merged crawler-frontier implementation adds an opt-in Overhauled coordinator for YuKKi-OS workers:

- **Bounded URL frontier:** canonicalization, allowlist enforcement, atomic batches, deduplication, pending/in-flight/unique caps, hostname lease pacing and bounded retries.
- **TLS 1.3 mTLS service:** certificate-fingerprint-to-tenant/worker binding, bounded HTTP ingress, lease renewal, completion and expiry fencing through the versioned `crawl-fabric/1` contract.
- **Worker dispatch adapter:** `CrawlWorkerDispatchAdapter` can submit application-prepared bounded work to the existing class-aware `ClassWorkerPool`, NUMA queues and `WorkerAdmissionBudget`, with heartbeat renewal while queued or executing.
- **Clear data ownership:** YuKKi remains the only URL-fetch authority and keeps HTML, YCR1 extraction and optional YCE1 `--execute-wasm` page processing local. Overhauled receives URL metadata and lease lifecycle messages; it does not fetch URLs or receive page bodies.
- **Compatibility:** the coordinator is opt-in, in-memory and separate from BRK1/BRK2. The default broker path and existing wire identities remain unchanged.

The coordinator is not durable job storage and does not provide exactly-once execution. Lease expiry can reassign work. The scheduler adapter is a separate embedding API for already-prepared work; it does not automatically route crawler page fetches through the broker. See [Distributed crawler frontier](docs/CRAWL_FRONTIER.md) and [architecture](docs/ARCHITECTURE.md).

## v1.15.0 platform allocator release

Building on Linux generic-compute payload placement introduced in v1.14.0, [PR #115](https://github.com/rakshas-oss/overhauled/pull/115) extends the broker-owned payload allocator:

- **Linux:** bounded reusable page-aligned arenas; the exact payload lease is verified page-by-page with `move_pages`.
- **Windows/MSVC:** `VirtualAllocExNuma` node-local mappings and per-page `QueryWorkingSetEx` verification. Interleave uses segmented, page-aligned 64 KiB stripes across process-visible memory nodes; every stripe is verified before the broker reports success.
- **macOS:** bounded anonymous `mmap` plus `mincore` residency snapshots. macOS cannot bind/query a NUMA node through this backend: `prefer` reports fallback (`node_unavailable`) and mandatory `bind`/`interleave` reject.

The native Windows and macOS workflow passed broker builds, allocator/residency tests and broker-service regression tests. Wasmtime composition and ordinary broker requests remain outside this opt-in placement path. These capabilities are included in the published v1.15.0 source release.

## Who this is for

- **C++ and systems developers** embedding placement, worker-fabric, or numeric aggregation components in native applications.
- **Infrastructure operators** running a bounded broker service for workloads arriving over BRK1 or BRK2.
- **Accelerator engineers** integrating eligible GPU workloads or the opt-in Linux Ethos-U85 DRM path, while retaining a CPU-only operating mode.
- **YuKKi-OS integrators** connecting a control plane's workload directives to broker-side admission, scheduling, and execution.

## What Overhauled provides

### Math Fabric computational subsystem

Math Fabric is integrated directly into Overhauled as the `Overhauled::math_fabric`
CMake target. It provides allocation-free vector arithmetic, dot product, L2
norm, strided row-major matrix multiplication, prepared matrix plans with disjoint
tile execution for submission to the existing worker pool, and the existing
pairwise multivariate statistics API through one public umbrella header. The direct CPU kernels are a synchronous, caller-buffered reference path. The
backend contract describes operation, data-type and memory-domain capabilities,
non-owning device buffers, alignment, striding, async execution and mixed-domain
support. Selection does not copy or migrate buffers and can enforce strict
no-fallback device requirements. This section describes the original CPU/API integration. Subsequent merged work adds the opt-in CUDA sparse Lanczos paths and the bounded NPU SpMV/QNN HTP adapter described below; it does not add a broker operation or protocol change. See [Math Fabric](docs/MATH_FABRIC.md) and [NPU sparse Lanczos](docs/NPU_SPARSE_LANCZOS.md).

The opt-in Linux Ethos-U85 sparse SpMV adapter is now available through
`EthosU85SparseSpmvExecutor` when `ENABLE_ETHOSU_DRM=ON`. It executes a
matrix-specialized Vela `YU85BND1` bundle, bound to the exact canonical CSR
matrix by a `Y85CSR1` calibration sidecar. The graph must be compiled
separately; the runtime does not synthesize arbitrary Vela graphs. Quantization
limits, input envelope, int8 saturation, bundle identity and workspace are
checked before results are committed. This is an SpMV primitive only: the
Lanczos basis, FP64 reductions and final residual checks remain host-side.
Physical U85 execution and performance still require target-board validation.
See [Ethos-U85 bundle and sparse SpMV format](docs/ETHOSU_U85_BUNDLE.md).


- **Broker and protocol:** BRK1 compatibility and BRK2 framing, bounded request handling, validation, admission limits, and response telemetry.
- **Allocator-verified BRK2 payload placement:** apply field 14 intent to generic compute payloads through bounded page-aligned arenas on Linux and Windows/MSVC. `honored` requires verification of every page in the exact lease (`move_pages` on Linux; `QueryWorkingSetEx` on Windows). macOS uses `mmap` plus `mincore` residency telemetry only and never claims NUMA locality; unsupported scope or failed verification produces explicit fallback/rejection.

- **CPU worker fabric:** isolated workload classes, queueing, Linux CPU/NUMA discovery and affinity where supported, plus bounded worker elasticity.
- **Backend selection:** CPU-first policy with optional CUDA/TensorRT, Windows ARM64 Qualcomm QNN (Adreno GPU and Hexagon HTP/NPU), and Linux Ethos-U85 support. A device preference is a request, not a guarantee; the broker response identifies the backend actually selected.
- **Math Fabric:** an in-process heterogeneous execution contract plus direct CPU reference kernels for vector operations, reductions, matrix multiplication, and pairwise multivariate stream statistics. Backend capabilities and native memory domains are explicit; selection is allocation-free and does not impose a copy-first path or another broker/scheduler hop.
- **Distributed crawler coordinator (opt-in):** bounded `crawl-fabric/1` URL leasing over TLS 1.3 mTLS, plus a distinct adapter for prepared application work on existing broker worker classes.
- **Authenticated handoff ingress:** an optional TLS 1.3 mTLS HTTP listener accepts the dedicated prepare/chunks/activate endpoints and keeps certificate-to-tenant binding separate from signed sender and publisher verification.
- **WASM handoff execution lane:** a dedicated 1–64 worker executor isolates deployment-control tasks from broker and crawler queues. Submission is non-blocking, queue count and caller-accounted retained bytes are bounded, saturation is rejected, callback exceptions are contained, and accepted work drains at shutdown. This is a scheduling boundary—not by itself an OS sandbox or a durable deployment store.

## Where it fits in the ecosystem

Overhauled is the broker/execution tier, not the distributed control plane. [YuKKi-OS](https://github.com/rakshas-oss/YuKKi-OS) owns peer coordination, workload semantics, stream and spatial processing, and host-side WebAssembly composition. Overhauled receives compatible broker work and owns local admission, worker scheduling, CPU/NUMA placement, and backend dispatch. The integration is explicit: configure compatible BRK endpoints and protocol settings on both sides; building or running one repository does not automatically launch the other.

Crawler HTTP/HTTPS access remains in the YuKKi-OS native host under its URL,
DNS, robots, pacing and byte policies. Its YCR1/YCE1 guests receive bounded
input and do not receive sockets or unrestricted network access. Overhauled's
`crawler_metrics` library aggregates normalized numeric page observations; it
does not fetch URLs or accept raw HTML. The optional mTLS handoff HTTPS service
is a separate artifact-deployment API, not a crawler proxy and not TLS for the
ordinary BRK1/BRK2 listener.

## Cross-domain research architecture

Overhauled contributes the broker-side execution, placement, and computational
building blocks for several connected research directions. These are
interoperable engineering areas, not a claim that every proposed accelerator
or mathematical backend is already implemented.

### NUMA-aware scheduling and heterogeneous GPU/NPU execution

Overhauled combines bounded worker admission and CPU/NUMA-aware scheduling
with explicit backend selection for eligible CPU, GPU, and NPU workloads.
Placement requests are treated as intent: the broker reports the backend and
placement outcome it can establish rather than assuming that a preference was
honored. Linux and Windows payload-placement paths verify the pages in their
supported allocation scope; macOS reports residency observations, not NUMA
locality. The current placement implementation does not establish locality for
WASM linear memory, arbitrary caller-owned datasets, accelerator staging, or
GPU/NPU device memory.

The design is deliberately conditional. CPU remains the correctness baseline,
and accelerator execution is selected only when the workload, available
backend, data location, and transfer costs make it appropriate. The Math Fabric
backend contract describes heterogeneous capabilities without silently
copying or migrating caller buffers. Its current direct kernels are CPU
reference implementations; the contract must not be mistaken for completed
CUDA, QNN, TensorRT, Ethos-U85, or WASM Math Fabric adapters.

### Chaos-based computation and distributed eigensolvers

This direction connects deterministic Chaos Engine scheduling and workload decomposition with sparse numerical workloads, including distributed eigensolver experiments and Lanczos-based methods. Overhauled supplies the bounded CPU CSR/Lanczos reference, optional CUDA single- and multi-GPU sparse Lanczos paths, and a reusable NPU SpMV contract. The Qualcomm QNN HTP adapter implements that SpMV contract for matrix-specialized, quantized ONNX graphs. The merged opt-in NPU-backed Lanczos orchestration ([PR #154](https://github.com/rakshas-oss/overhauled/pull/154)) uses those sparse multiply adapters while Lanczos basis management, FP64 reductions, reorthogonalization, projected eigensolve and convergence decisions remain host-side. CPU residual verification is required.

Acceleration is workload-sensitive: sparse structure, synchronization, communication, memory movement, quantization error and available accelerators all affect whether distribution or offload is beneficial. CPU remains the correctness reference. The QNN adapter is opt-in, requires an explicit error budget and calibrated input envelope, and has not been physically validated on Snapdragon HTP hardware. The opt-in Ethos-U85 sparse SpMV adapter ([PR #153](https://github.com/rakshas-oss/overhauled/pull/153)) requires a matrix-specific compiled bundle and calibration; physical board qualification remains outstanding. The inference executor is not a generic CSR engine.

### WebAssembly execution, authenticated networking, and supervision

Overhauled integrates with YuKKi-OS's Wasmtime-based composition and supervised
worker model while providing broker-side execution and deployment boundaries.
The paired handoff path uses TLS 1.3 mutual authentication, certificate-to-
tenant binding, signed sender and publisher verification, bounded artifact
transfer, and explicit prepare/activate lifecycle handling. A bounded
deployment executor isolates handoff work from ordinary broker and crawler
queues.

These boundaries have distinct responsibilities: the authenticated handoff
service is an artifact-deployment API, not transport security for the ordinary
BRK1/BRK2 listener, and the deployment executor is not by itself an operating-
system sandbox. Guest containment, permissions, cancellation, and resource
limits remain explicit runtime responsibilities.

### Distributed crawling, multivariate computation, and accelerator use

Overhauled's optional crawler coordinator provides bounded URL admission,
deduplication, hostname-paced leases, and worker coordination over the
crawl-fabric/1 mTLS service. YuKKi-OS remains the URL-fetch authority and
retains page bodies and extraction/processor data locally; the coordinator
handles URL metadata and lease lifecycle rather than proxying page content.

After ingestion, YuKKi-OS can produce bounded, normalized numeric observations.
Overhauled's crawler_metrics and Math Fabric facilities can aggregate or
process those numeric inputs, and eligible numeric workloads can be submitted
through the broker's explicit CPU/GPU/NPU backend-selection path. This does not
mean crawler fetching, HTML extraction, or every multivariate operation is
automatically offloaded. Acceleration remains opt-in and subject to measured
benefit, backend capability, and resource limits.

### Integration principle

Across these areas, Overhauled is the bounded local execution and placement
tier. YuKKi-OS retains peer/control-plane authority, workload semantics,
crawler fetching, and host-side WebAssembly composition. The integration uses
explicit protocol and API contracts; it does not collapse the projects into a
single runtime or add an implicit scheduler hop to existing fast paths.

## Choose a starting point

- **Build and run without accelerator dependencies:** [CPU-only broker quick start](#quick-start-cpu-only-broker).
- **Embed the native libraries:** [Library guide](docs/LIBRARY.md).
- **Connect YuKKi-OS:** [interoperability guide](docs/YUKKI_INTEROP.md) and [broker protocol](docs/BROKER_PROTOCOL.md).
- **Enable physical Ethos-U85 execution:** [hardware requirements and bundle format](docs/ETHOSU_U85_BUNDLE.md).
- **Use Snapdragon X Elite GPU/NPU inference:** [Windows ARM64 QNN setup](docs/QNN_WINDOWS_ARM64.md).
- **Operate a deployment:** [operations runbook](OPERATIONS_RUNBOOK.md) and [deployment guide](DEPLOYMENT_GUIDE.md).

## Important deployment boundaries

The default CPU-only build is the baseline for development and CI. GPU and NPU paths require their respective build options, runtime dependencies, compatible hardware, and model inputs. The Qualcomm path is ONNX inference through QNN and does not accelerate arbitrary crawler or Wasm work. The Ethos-U85 executor is an opt-in Linux DRM path; simulated NPU mode is conformance emulation, not hardware acceleration. BRK framing is not transport authentication: deploy the broker on a trusted network or behind an authenticated protected transport. Review the deployment and security documentation before exposing a service.

## Release and package distribution

- **Latest GitHub source release:** [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) (2026-12-26 UTC); the Rust path remains experimental and opt-in.
- **Pinned YuKKi-OS interoperability baseline:** [v6.32.0](https://github.com/rakshas-oss/YuKKi-OS/releases/tag/v6.32.0) (2026-12-25 UTC), paired with Overhauled v1.21.0. The Rust preview does not change wire identities or require a new YuKKi-OS release; paired validation of the preview is separate.
- **Release assets:** v1.21.0 had no manually attached binary assets at verification; GitHub source archives are available for published tags.
- **External package publication:** GitHub source publication does not imply a Conan remote upload, vcpkg registry, Homebrew, Debian/RPM, crates.io or other package publication.
- **Historical tag note:** the older immutable v1.13.0 tag retains 1.12.0 metadata because its metadata synchronization merged after that tag was cut; it has not been rewritten.
- **External package baseline:** the vcpkg Git registry and Homebrew formula remain pinned to the separately verified 1.6.0 source/archive baseline.



## What's new in v1.16.0 (published 2026-12-05 UTC)

- **Distributed crawler coordinator:** add an optional bounded in-memory `CrawlFrontier` and TLS 1.3 mTLS HTTP service for the versioned `crawl-fabric/1` API.
- **Authenticated worker identities:** bind each client-certificate SHA-256 fingerprint to one tenant and worker ID; reject foreign identities and stale lease tokens.
- **Queue and lease bounds:** atomically admit bounded URL batches, deduplicate normalized URLs, pace lease assignment by hostname, cap pending/in-flight/unique work, and fence expired leases before reassignment.
- **Prepared-work dispatch:** add `CrawlWorkerDispatchAdapter` to send application-prepared work through the existing class-aware worker pool, NUMA queues and admission budget. Heartbeats cover queued and executing tasks.
- **Ownership boundary:** YuKKi-OS retains URL fetching, page policy, YCR1 and optional worker-local YCE1 processing. The coordinator transports URL metadata and lease state only; HTML does not enter Overhauled.
- **Compatibility and limits:** opt-in service, in-memory state, at-least-once lease semantics, no new BRK1/BRK2 fields or wire-identity changes. External registry/formula updates remain separate.

## What's new in v1.15.0 (published 2026-12-04 UTC)

- **Windows/MSVC payload placement:** allocate node-specific broker payload arenas with `VirtualAllocExNuma`; verify every touched page through `QueryWorkingSetEx` before reporting `honored`. Interleave uses verified segmented 64 KiB stripes when multiple process-visible memory nodes are available.
- **macOS residency backend:** use bounded anonymous `mmap` arenas and `mincore` to report a point-in-time resident-page snapshot. Do not report NUMA placement: `prefer` falls back with `node_unavailable`, while mandatory modes reject.
- **Strict ownership:** placement remains limited to the exact generic BRK2 request-payload lease. Typed WSM1/NXR1/MED1 paths, caller-owned crawler data, WASM linear memory and accelerator staging remain outside scope.
- **Fast-path isolation:** arena initialization is lazy and only occurs for explicit field 14 placement on the generic compute handler. Requests without placement and WSM1 lifecycle/task operations retain their existing path.
- **Native validation:** Windows/MSVC and macOS CI passed broker builds, allocator/residency verification and broker-service regression coverage.

This release does not alter BRK2 field 14/field 13 or existing protocol identities. Existing BRK1/BRK2/WSM1/NXR1/MED1 wire identities remain unchanged.

## What's new in v1.14.0 (published 2026-12-04 UTC)

- **Allocator-verified Linux NUMA placement:** add bounded reusable page-aligned payload arenas for explicit BRK2 field 14 requests on the generic compute handler. Arena capacity defaults to 4 MiB per node and 16 MiB total. Placement policy is applied before first touch and every page in the active lease is queried with `move_pages`; `honored` is returned only after the exact payload allocation verifies. The successful outcome is point-in-time residency evidence, not a promise against later kernel page migration.
- **Fail-closed portability:** Windows/MSVC and macOS report `allocator_unavailable` fallback for `prefer` and reject mandatory `bind`/`interleave`. CPU affinity, processor-group placement and NUMA topology discovery are not memory-placement proof.
- **Typed path limits:** NXR1/MED1/WSM1 remain `unsupported_scope`; the first implementation leases the whole payload, so a smaller `max_bytes` falls back/rejects instead of claiming partial placement. No claim is made for crawler buffers, caller-owned data, WASM linear memory or accelerator memory.
- **Compatibility:** BRK2 field 14/field 13 encoding and existing BRK1/BRK2/WSM1/NXR1/MED1 identities are unchanged. Requests without field 14 retain the existing no-arena/no-extra-copy path.

[BRK2 placement contract](docs/BRK2_LOCALITY_PLACEMENT_V1.md) · [Versioning](docs/VERSIONING.md) · [Release notes](docs/RELEASE_NOTES.md).

## What's new in v1.13.0 (published 2026-12-04 UTC)

- **Native TLS 1.3 mTLS handoff ingress:** add an opt-in HTTPS listener for the dedicated prepare, chunks and activate routes. It requires a verified client certificate and binds the leaf-certificate SHA-256 fingerprint to one configured tenant plus an exact Ed25519 sender issuer/subject/key ID. The receiver still checks signed sender metadata, publisher provenance, audience, expiry, replay and artifact digests.
- **Bounded deployment executor:** isolate handoff work from broker and crawler queues with fixed workers, non-blocking admission, task-count and retained-byte budgets, exception containment and orderly drain. Ordinary BRK, crawler, NXR1, MED1 and stream traffic does not pass through this executor.
- **Qualcomm QNN inference on Windows ARM64:** add optional ONNX Runtime execution for Adreno GPU and Hexagon HTP/NPU, with same-model CPU fallback. This path is for explicit numeric inference requests; it does not accelerate crawler fetching, HTML extraction or arbitrary WebAssembly workloads. The broker response is authoritative for which backend ran.
- **Adversarial paired coverage:** extend YuKKi-OS/Overhauled handoff validation across the mTLS listener, signed receiver, bounded executor and protocol interoperability.

**Build gates:** the mTLS listener is OFF by default and requires BUILD_BROKER=ON, ENABLE_WASM_HANDOFF=ON, ENABLE_WASM_HANDOFF_HTTP=ON, Boost.JSON 1.75+ and OpenSSL SSL. QNN is separately opt-in with ENABLE_QNN=ON on Windows ARM64 and the Qualcomm ONNX Runtime QNN package.

**Deployment limits:** the new HTTP service is separate from the BRK1/BRK2 TCP listener; it does not wrap broker traffic in TLS. The Linux wasm_handoff_httpd bootstrap has no runtime activation callback and cannot activate workloads. Replay journaling does not persist staged artifacts or runtime state, and the shared-Store Wasmtime bridge is not a hostile multi-tenant sandbox. The vcpkg registry and Homebrew formula have not been advanced from the verified 1.6.0 baseline.

[Handoff mTLS guide](docs/WASM_HANDOFF_MTLS_HTTP.md) · [QNN Windows ARM64 guide](docs/QNN_WINDOWS_ARM64.md) · [Release notes](docs/RELEASE_NOTES.md) · [Versioning](docs/VERSIONING.md).


## What's new in v1.12.0 (published 2026-12-01)

- **Deadline-aware activation:** non-blocking activation admission reports `activation_busy` instead of waiting behind another activation; validation and activation callbacks receive a shared monotonic deadline.
- **Bounded supervised worker primitive:** add an opt-in POSIX process runner with bounded admission, IPC input/output ceilings, resource limits, wall-time enforcement, process-group termination and child reaping.
- **CPU-only validation:** add worker IPC, saturation, timeout-cleanup and byte-limit tests to the CTest smoke selection.
- **Compatibility:** BRK1/BRK2/WSM1/NXR1/MED1 wire identities remain unchanged.
- **Security boundary:** the worker runner is not yet connected to production Wasmtime compilation/activation and is not a complete OS sandbox. Filesystem/network namespaces, seccomp, UID/GID dropping and Windows Job Objects are not provided; callback deadlines remain cooperative.

[Release notes](docs/RELEASE_NOTES.md) · [Versioning and security boundaries](docs/VERSIONING.md) · [Packaging](docs/PACKAGING.md).

## What's new in v1.11.2 (published 2026-11-28)

- **Version metadata synchronization:** align the CMake project, Conan recipe, and root vcpkg manifest at 1.11.2.
- **Scope:** metadata and documentation only. No runtime implementation, public API, dependency, or BRK1/BRK2/WSM1/NXR1/MED1 wire behavior changed.
- **Package boundary:** the vcpkg registry port and Homebrew formula remain pinned to the separately verified 1.6.0 source archive. No external registry, Conan remote, or Homebrew publication is implied.

---

## What's new in v1.11.1 (published 2026-11-27)

- **Version metadata synchronization:** advance the CMake project, Conan recipe and root vcpkg manifest together to 1.11.1.
- **Scope:** release metadata and documentation only. No runtime implementation, public API, dependency set, or BRK1/BRK2/WSM1/NXR1/MED1 wire behavior changes are included.
- **Package boundary:** the vcpkg registry port and Homebrew formula remain pinned to the separately verified 1.6.0 source archive. No external registry, Conan remote or Homebrew publication is implied.

## What's new in v1.11.0 (published 2026-11-26)

- **Bounded multivariate stream statistics:** add the standalone C++17 Overhauled::multivariate_stats library for online pairwise covariance and Pearson correlation over up to 32 normalized dimensions.
- **Missing-data semantics:** pairwise deletion preserves missing dimensions instead of coercing them to zero. Each matrix cell has its own pairwise sample count, which consumers must inspect before interpreting covariance or correlation values.
- **Fixed-memory shard reduction:** keep one accumulator per worker or NUMA shard and merge at an application-controlled barrier; no shared hot lock or stream-length-proportional sample storage is required.
- **Transactional validation:** reject invalid dimensions, non-finite present values, invalid masks and counter/numerical overflow without partially mutating accumulator state.
- **CPU-only boundary:** this is a numeric aggregation library, not a network listener, document parser, broker operation or automatic YuKKi-OS adapter. It does not imply GPU/NPU execution or a measured performance gain.

See Multivariate stream aggregation (docs/MULTIVARIATE_STREAMS.md) for the exact data contract and tests.

## What's new in v1.10.0 (published 2026-11-26)

- **Constant-memory crawler metrics:** add the standalone C++17 `Overhauled::crawler_metrics` library with public header `crawler_metrics.h`. It accepts normalized `PageObservation` values and accumulates page success/failure counts, bytes, links, fetch/extraction duration statistics, and bounded histogram percentile upper bounds.
- **Shard-friendly aggregation:** keep one unsynchronized fixed-memory accumulator per worker/NUMA shard and merge at a barrier. Counter overflow and self-merge are rejected without partial mutation.
- **YuKKi-OS crawler pairing:** designed to consume normalized records emitted by the YuKKi-OS v6.21 crawler. Integration is caller-driven; no raw HTML enters Overhauled and no BRK operation is added.
- **CPU-only semantics:** the metrics library is a deterministic CPU reduction component. It does not add GPU/NPU crawler dispatch, execute crawler network requests, or imply measured crawler throughput.

See [Crawler metric aggregation](docs/CRAWLER_METRICS.md) for the observation contract, examples and limitations.

## What's new in v1.9.0 (published 2026-11-26)

- **Bounded broker sessions:** cap accepted client sessions at 1,024 and expose `--max-clients`. The implementation remains one blocking I/O thread per admitted client; this is a hard thread ceiling, not an event-driven I/O pool.
- **Private broker listener:** add `--bind-address` and `--require-mtls-proxy`. Strict proxy mode rejects any non-loopback listener address so the plaintext broker socket cannot be exposed remotely behind the TLS terminator.
- **TLS 1.3 sidecar profile:** add stunnel client/server examples with client-certificate verification, server-chain and hostname verification, loopback forwarding and documented certificate-rotation boundaries. This is external TLS termination, not a native TLS listener.
- **Replay persistence:** allow `ReplayGuard` to append accepted nonces to a private journal, fsync each record before acknowledging success, and restore unexpired entries after a single-process restart. The journal is capped at 64 MiB and fails closed on malformed data or write/sync/capacity errors.
- **Cross-platform journal I/O:** use POSIX fsync/0600 permissions and Windows commit/file APIs where supported by the build target.

### Deployment boundary

The mTLS proxy protects the broker connection in transit, but its verified certificate identity is not yet propagated into signed artifact-sender authorization. Replay-nonce persistence does not persist staged module bytes, prepared sessions, active-release state or runtime activation. The existing thread-per-client model remains bounded but is not the planned fixed event-driven I/O pool.

## What's new in v1.8.0 (published)

- **Explicit BRK2 GPU preference:** an explicit `device_preference=gpu` bypasses only the automatic minimum-byte offload heuristic; GPU availability, forced-CPU mode and exact-CPU/verification policy remain authoritative. Broker responses continue to report the backend actually selected.

- **Authenticated receiver state machine:** verify deployment-sender signatures and artifact-publisher provenance using separate trust stores; bind issuer, subject, audience and key ID; enforce expiry, nonce/replay checks and digest validation.
- **Prepare, transfer and activation:** accept bounded sequential chunks, produce signed prepare decisions and activation receipts, and preserve the previous active release when validation or activation fails.
- **Runtime bridge:** when both ENABLE_WASM_RUNTIME and ENABLE_WASM_HANDOFF are enabled, the optional Wasmtime bridge compiles the staged module set and promotes the resulting release atomically through the configured runtime callbacks.
- **Optional WasmEdge adapter:** ENABLE_WASMEDGE_RUNTIME=ON adds a separate WasmEdge 0.18.1 C API backend for bounded core-Wasm validation and a narrow () -> i32 invocation ABI. It does not replace Wasmtime or enable WASI/WASI-NN plugins; see [WasmEdge runtime](docs/WASMEDGE_RUNTIME.md).
- **Admission and flood controls:** enforce concurrent-session, staged-byte, module/chunk, global/per-sender message-rate and ingress-byte limits with bounded sender accounting.
- **Untrusted streams remain available:** NXR1, MED1 and media/stream-relay data paths do not require a WASM publisher key. They remain subject to their own frame, size, connection, rate and backpressure limits.
- **Independent feature gates:** ENABLE_WASM_HANDOFF=ON enables the receiver API and requires OpenSSL Crypto; ENABLE_WASM_RUNTIME=ON enables the optional Wasmtime composition feature; ENABLE_WASMEDGE_RUNTIME=ON enables the separate optional WasmEdge adapter. None changes the default build.

**Deployment boundary:** the receiver is not yet wired into the ordinary BRK1/BRK2 TCP listener. A caller must provide an authenticated protected transport (mTLS 1.3 or equivalent), bind transport identity to the signed sender, and provide durable replay/staging where restart-safe guarantees are required. The current shared-Store Wasmtime embedding is not a multi-tenant sandbox, and the v1.8 release did not claim complete remote deployment through the broker listener.

## YuKKi-OS crawler metric integration

Overhauled provides reusable caller-driven computational components. Math Fabric unifies CPU-first numerical kernels and pairwise multivariate statistics; crawler_metrics remains a separate fixed-memory page-report aggregation library. These are in-process APIs, not automatic broker operations or implicit YuKKi-OS routes. See docs/MATH_FABRIC.md, docs/CRAWLER_METRICS.md and docs/MULTIVARIATE_STREAMS.md.

## Package managers

The vcpkg port and Homebrew formula are maintained alongside the source. They
target the portable CPU-only build; optional CUDA/TensorRT and WASM handoff
features remain separately enabled. See
[package-manager installation and publication](docs/PACKAGING.md).

## Capabilities

- NVLink-aware topology detection, sticky home-GPU affinity, and queue-aware placement.
- Heuristic backend dispatch: forced/safety-sensitive work remains CPU-first; eligible NPU inference requires an available executor, and data-parallel GPU work must meet the configured offload threshold.
- Broker responses report the backend actually selected; a BRK2 device preference is a request, not proof of hardware execution.
- BRK1/v1 compatibility and BRK2/v2 TLV framing on the same TCP listener.
- A shared Rust/C++ protocol conformance corpus and CPU-only test suite.
- Opt-in mainline Linux DRM Ethos-U85 executor, with a documented Vela-generated `YU85BND1` bundle format.
- Optional CUDA/TensorRT GPU runtime features; deterministic CPU-only broker operation remains available.
- Isolated Control, RealtimeSpatial, Throughput, ExactCpu and Inference worker pools with bounded process-wide admission and in-flight memory budgets.
- Deadline-aware spatial queue ordering, dynamically sized Linux CPU masks, nested NUMA/CPU-group placement, and BRK2 queue/service/worker telemetry.
- Per-class, per-CPU-group queue locks isolate scheduler contention;
  realtime deadline insertion uses ordered leaf-queue entries, and worker CPU
  affinity is stable within the worker's validated CPU-group assignment.
- Worker queues are sharded by LLC/CPU group within each process-visible NUMA
  node. Workers prefer their home group, steal within the NUMA parent next, and
  cross NUMA domains only as a fallback.
- Topology validation enforces machine cpuset -> NUMA node -> CPU-group
  containment, sibling disjointness, and bounded depth/fanout. Dynamic CPU masks
  support CPU IDs beyond the legacy CPU_SETSIZE boundary.
- Large-host worker limits are 16,384 total (4,096 elastic); automatic sizing
  targets physical cores and is capped at 4,096 workers.

## v1.2.0 published feature baseline

The published v1.2.0 release added a broker-side worker fabric coordinated with
YuKKi-OS workload directives:

- Five worker classes: Control, RealtimeSpatial, Throughput, ExactCpu and
  Inference, each with an isolated queue and reserved worker pool.
- RealtimeSpatial requests use earliest-deadline-first ordering when an
  absolute deadline is present; equal deadlines retain admission order.
- Process-wide outstanding-request and in-flight-memory budgets remain held
  until execution completes, including after client disconnect.
- Linux topology discovery builds a bounded machine -> NUMA -> LLC/CPU-group
  tree from the process affinity mask and sysfs, validates every child cpuset
  against its parent, and uses dynamically sized worker affinity masks.
  Telemetry reports a NUMA node only when affinity was successfully applied.
- Optional BRK2 request fields 11–13 carry worker class, logical spatial
  affinity and preferred NUMA node. Optional response fields 8–12 report
  worker class, queue wait, service time, worker ID and applied NUMA node.
- The dataset benchmark can exercise class, affinity, NUMA and deadline
  behavior and report queue/service measurements.
- Per-class queues are sharded across eligible CPU groups inside NUMA nodes. Optional elastic
  workers use weighted RealtimeSpatial/Throughput/Inference service with
  process-wide per-class ceilings; Control and ExactCpu remain dedicated.

BRK1 remains on the legacy Throughput queue and preserves its backend
selection semantics. Existing BRK1/BRK2/WSM1 envelope identities and required
fields are unchanged. Deadlines are broker request bounds, not preemption or
hard real-time guarantees. See
[YuKKi-aware worker fabric](docs/YUKKI_WORKER_FABRIC.md).

## What's new in v1.4.0

The v1.4.0 candidate adds the BRK2 locality-placement codec shared with
YuKKi-OS:

- **Request field 14:** bounded nested-TLV decoding for locality intent with
  extension version, scope, mode, optional NUMA-node, payload-size, duplicate
  field and unknown-critical-field validation.
- **Response field 13:** encodes the placement outcome returned by an allocator.
  An absent result means unknown/not applied; it must never be interpreted as
  successful placement.
- **Old-peer behavior:** `prefer` is non-critical; `bind` and `interleave`
  require the critical bit and cannot be silently ignored by older peers.

This is protocol codec support only. The broker does not yet allocate,
apply or verify payload memory placement. It does not establish physical
NUMA locality for request buffers, WASM linear memory, datasets, accelerator
staging, GPU VRAM or NPU memory. The existing BRK1/BRK2/WSM1 envelope
identities remain unchanged.

See [architecture](docs/ARCHITECTURE.md) and the
[YuKKi-aware worker fabric](docs/YUKKI_WORKER_FABRIC.md).

## Throughput and energy-efficiency model

The documented four-GPU A100 benchmark at eight concurrent clients reports 87.3 ops/s for NVLink-aware placement versus 58.4 ops/s for blind round-robin placement—approximately **49.5% higher throughput** in that workload.

A conditional energy-per-operation estimate can be derived from those throughput figures: **if average total system power is equal in both runs**, the higher-throughput configuration would use approximately **33.1% less energy per completed operation** (1 − 58.4 / 87.3). This is a normalized model, not a measured power reduction or a guaranteed electricity-bill saving. The benchmark does not report wall power, GPU-board power, host power, workload duty cycle, or facility overhead. Actual OPEX depends on measured system power, operating hours, utilization, and the local electricity tariff.

For a deployment, estimate annual energy cost as:

`annual kWh = average system kW × operating hours`

`annual electricity cost = annual kWh × tariff per kWh`

Compare both schedulers on the same hardware and workload while recording wall power and completed work. See [docs/BENCHMARK_RESULTS.md](docs/BENCHMARK_RESULTS.md) for the benchmark context.

## Backend selection and operational boundaries

The broker selects a backend before GPU placement. Forced CPU and unverified
exact-precision, verification-sensitive, or cryptographic profiles remain on
CPU. NPU execution requires an inference profile, the service-side enable gate,
and an available concrete executor. `--npu-simulated` is CPU emulation for
conformance only; physical Ethos-U execution is an opt-in Linux DRM path with
a compatible Vela `YU85BND1` bundle. A BRK2 device preference requests a
backend; the response is the authoritative report of what actually ran.

The broker's wire preference is not a substitute for a task's real semantics.
CPU retry after accelerator failure is only safe for operations that are
idempotent and explicitly marked fallback-safe. Review
[Architecture](docs/ARCHITECTURE.md) before changing dispatch policy.

## Control-plane and WASM boundary

YuKKi-OS remains the control plane and the host for its WSM1 guest-execution
path; Overhauled owns broker execution, protocol dispatch and accelerator
placement. WSM1 carries host-prepared task data and module-version lifecycle
metadata. It does not upload executable Wasm modules, and it does not activate
the native Wasmtime API.

Separately, Overhauled provides an opt-in native Wasmtime C API composition
path through `ENABLE_WASM_RUNTIME=ON`. Applications using that API compile and
compose core-Wasm modules inside the Overhauled process. This is an independent
execution path, not an automatic YuKKi-OS handoff. Its CI-supported dependency
is Wasmtime C API v51.0.1 on Linux x86_64. The initial runtime shares one Store
and resource domain; it is not a complete multi-tenant sandbox. See [native
Wasmtime runtime composition](docs/WASM_RUNTIME_COMPOSITION.md), [WSM1
interoperability](docs/WASM_INTEROP.md), and the [YuKKi-OS composition
guide](https://github.com/rakshas-oss/YuKKi-OS/blob/main/docs/WASM_PROGRAM_COMPOSITION.md).

## Cross-repository multivariate benchmark bridge

There are two complementary benchmark entry points, with different scopes:

- YuKKi-OS's browser runner executes its local spatial module in Node's
  WebAssembly runtime. When broker mode is enabled, it additionally submits
  host-prepared numeric fixture records directly to this broker over BRK2.
- This repository's dataset broker runner reads the shared version-1 dataset
  manifest and measures native broker ingress, dispatch, worker/batch
  concurrency, response latency, and actual backend telemetry.

Neither path sends executable Wasm modules to this broker. The browser
benchmark leg is ordinary BRK2 inference traffic, not a WSM1 guest task or
lifecycle operation. YuKKi-OS remains authoritative for manifest semantics,
spatial processing, resolver-derived locality hints, and the eigensolver.
Overhauled owns broker dispatch, worker-class queues, process-local Linux
NUMA discovery/CPU affinity, GPU topology/placement, and CPU/GPU/NPU execution.
The two repositories therefore keep workload-level topology semantics
separate from broker-local worker placement.

See [Dataset-driven BRK2 broker benchmarks](docs/DATASET_BROKER_BENCHMARK.md),
[YuKKi-OS benchmarking guide](https://github.com/rakshas-oss/YuKKi-OS/blob/main/docs/BENCHMARKING.md),
and [YuKKi-OS interoperability](docs/YUKKI_INTEROP.md).


## Architecture map — full-colour ANSI palette

![Overhauled broker and execution architecture diagram](docs/diagrams/overhauled-architecture.svg)

Overhauled is the broker and execution tier. It validates BRK1/BRK2 frames,
applies bounded admission, routes requests into five isolated worker-class
queues with nested CPU-group/NUMA shards, performs broker-local Linux
CPU-group/NUMA affinity where supported, and uses hierarchical work stealing
(home group -> sibling groups -> remote NUMA) with bounded class-aware elasticity
before dispatching eligible work to CPU/GPU/NPU backends. It does not duplicate
YuKKi-OS workload semantics or spatial resolution: YuKKi selects the class
and sends an optional affinity key, deadline and preferred-NUMA hint;
Overhauled resolves that hint against its own process-allowed CPU topology and
reports the NUMA node only if thread affinity succeeds. BRK2 field 7 reports
the actual backend; optional fields 8–12 report worker and placement telemetry.
WSM1 remains task/lifecycle metadata, not a Wasm runtime; Wasmtime compilation,
guest isolation and execution remain on the YuKKi-OS host.

The accompanying terminal sketch uses 24-bit ANSI colours:
`bash docs/diagrams/print-ansi.sh`. GitHub does not render terminal escape
sequences inside Markdown code blocks, so the README embeds the equivalent
full-colour SVG.


## Quick start: CPU-only broker

```bash
git clone https://github.com/rakshas-oss/overhauled.git
cd overhauled
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DENABLE_CUDA=OFF \
  -DENABLE_TENSORRT=OFF \
  -DBUILD_BROKER=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./build/broker_server 9090 --cpu-only
```

This mode is useful for CI, development, and non-GPU hosts. The service uses bounded broker framing, but the protocol is not an authentication layer; deploy it only on a trusted network or behind an authenticated transport.

## Optional Ethos-U85 Linux DRM backend

Physical NPU execution is opt-in and requires Linux with a kernel exposing the mainline Ethos-U DRM UAPI, plus a compatible Vela-generated bundle. Configure and build with:

```bash
cmake -S . -B build -DENABLE_ETHOSU_DRM=ON -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF -DBUILD_BROKER=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

Then launch using a `YU85BND1` model bundle:

```bash
./build/broker_server 9090 --npu-ethosu-bundle model.yu85
./build/broker_server 9090 --npu-ethosu-bundle model.yu85 --ethosu-device /dev/dri/renderD128
```

`--npu-simulated` is CPU emulation for CI/conformance, not hardware acceleration. See [docs/ETHOSU_U85_BUNDLE.md](docs/ETHOSU_U85_BUNDLE.md).

## Other build modes

```bash
# CUDA-aware placement, without TensorRT
cmake -S . -B build -DENABLE_CUDA=ON -DENABLE_TENSORRT=OFF

# TensorRT runtime server (requires CUDA and user-provided TensorRT)
cmake -S . -B build -DENABLE_CUDA=ON -DENABLE_TENSORRT=ON -DTENSORRT_ROOT=/path/to/tensorrt
```

## Security hardening

Placement validates non-empty GPU topology, model registry access is synchronized, and the optional TensorRT runtime enforces bounded framed input handling. The BRK2 response encoder caps error text to configured limits. These checks do not provide transport authentication. Review [docs/SECURITY_HARDENING_NOTES.md](docs/SECURITY_HARDENING_NOTES.md) and deploy network services behind an authenticated transport boundary.

## Documentation

- [Distributed crawler frontier and mTLS coordinator](docs/CRAWL_FABRIC_V1.md)

- [Broker protocol](docs/BROKER_PROTOCOL.md) · [BRK2 conformance](docs/BRK2_CONFORMANCE_V1.md) · [BRK2 locality placement v1](docs/BRK2_LOCALITY_PLACEMENT_V1.md) · [Executable BRK corpus](docs/BRK_CONFORMANCE_V1.md)
- [YuKKi-OS interoperability](docs/YUKKI_INTEROP.md) · [WASM interoperability](docs/WASM_INTEROP.md)
- [Ethos-U85 bundle and hardware boundary](docs/ETHOSU_U85_BUNDLE.md) · [NPU sparse Lanczos and QNN HTP SpMV](docs/NPU_SPARSE_LANCZOS.md) · [Math Fabric](docs/MATH_FABRIC.md) · [YuKKi-aware worker fabric](docs/YUKKI_WORKER_FABRIC.md)
- [Qualcomm Windows ARM64 QNN GPU/NPU inference](docs/QNN_WINDOWS_ARM64.md)
- [Architecture and runtime decision model](docs/ARCHITECTURE.md) · [Library guide](docs/LIBRARY.md) · [Versioning](docs/VERSIONING.md)
- [Heuristic and backend-selection verification](docs/SYSADMIN_HOWTO.md)
- [System administration step-by-step](docs/SYSADMIN_HOWTO.md) · [Operations runbook](OPERATIONS_RUNBOOK.md) · [Deployment guide](DEPLOYMENT_GUIDE.md)
- [Publishing](docs/PUBLISHING.md) · [Release notes](docs/RELEASE_NOTES.md) · [Benchmarks](docs/BENCHMARK_RESULTS.md) · [Dataset-driven BRK2 workloads](docs/DATASET_BROKER_BENCHMARK.md)
- [Security hardening notes](docs/SECURITY_HARDENING_NOTES.md)\n- [Distributed crawler frontier](docs/CRAWL_FRONTIER.md)

## License

MIT License — see [LICENSE](LICENSE). Optional CUDA Toolkit and TensorRT components are user-supplied proprietary NVIDIA software, not redistributed under this project's license; see [NOTICE](NOTICE).


## Distributed crawler frontier (opt-in)

Overhauled can host the mTLS-protected, bounded URL lease coordinator for multiple YuKKi-OS crawler workers. YuKKi retains URL/DNS/robots enforcement and performs fetch/extraction locally; this service coordinates deduplication, hostname pacing, worker leases and reassignment. It sends no page HTML through the coordinator and does not add a broker hop to the default crawler path. See [Distributed crawler frontier](docs/CRAWL_FRONTIER.md).

## YuKKi-OS service discovery

YuKKi-OS can advertise reachable Overhauled broker endpoints through its authenticated peer mesh using bounded lease-based gossip. This does not make the broker a direct DHT participant; BRK1/BRK2 transport remains independently secured. See [YUKKI_BROKER_DISCOVERY.md](docs/YUKKI_BROKER_DISCOVERY.md).


## Optional CUDA-resident sparse Lanczos

Math Fabric now exposes an opt-in single-GPU Lanczos entry point in
`sparse_lanczos_cuda.h`. It keeps the CSR matrix, Krylov basis, sparse
matrix/vector products, vector updates, and two-pass reorthogonalization on
the device for the duration of a solve. The compact projected eigenproblem is
solved on the host, and the final eigenvector is copied back once.

The API is separate from the CPU reference and is never selected implicitly.
Device allocations are bounded by a caller-selected budget capped at 512 MiB;
the Krylov basis retains the existing 32 MiB limit. CPU-only builds return
`CudaStatus::unavailable` through a stub. CUDA hardware tests skip when no
device is available.

This first implementation prioritizes deterministic execution and bounded
resource use. Scalar reductions currently use deterministic serial device
kernels and synchronize scalar results with the host; this is a correctness
foundation, not a performance claim. Benchmark the complete solve against
the CPU reference before considering optimized reductions or dispatch. No
crawler, broker, worker scheduler, or default runtime path is changed.


## Multi-GPU and NPU sparse-fabric planning

The optional `sparse_fabric.h` API adds deterministic, bounded row partition
planning for symmetric CSR Lanczos workloads across up to 16 initialized
accelerator devices. It can describe CUDA GPUs and NPU devices in the same
device group, but a device is admitted only when its registered runtime
explicitly reports FP64 CSR SpMV, deterministic reductions, and the required
cross-device reduction capability.

Partitions are contiguous CSR row ranges and are weighted by caller-supplied,
measured relative throughput. The planner validates device identities,
capability declarations, memory budgets, and the existing 32 MiB Krylov-basis
limit before publishing any partition. Multi-device data exchange requires
peer transfer on every device or an explicitly permitted, bounded host-staging
path. No hidden copies or runtime device discovery occur in this planning API.

This planner remains a capability-gated description of multi-device FP64 Lanczos eligibility; it is distinct from both quantized NPU SpMV adapters. The QNN HTP adapter executes a matrix-specialized quantized SpMV graph, and the Ethos-U85 adapter executes a Vela-compiled matrix-specialized int8 graph through Linux DRM. Neither provides FP64 sparse arithmetic or deterministic cross-device reductions, so an NPU without those capabilities remains ineligible for FP64 multi-device Lanczos. Simulated NPU execution is not hardware acceleration. Physical Snapdragon HTP and Ethos-U85 validation, cross-device collectives and measured GPU/NPU crossover remain separate milestones. The CPU reference, crawler hot path, broker protocol and scheduler policy are unchanged.


## Bounded NPU sparse SpMV implementations

Math Fabric exposes the merged NpuSpmvExecutor contract and csr_spmv_npu dispatch wrapper for one bounded CSR sparse matrix/vector product. The wrapper validates canonical CSR, dimensions, finite values, cancellation and workspace limits, and commits staged output only after successful execution. Callers can provide reusable disjoint staging memory for iterative workloads.

The optional Qualcomm QNN HTP adapter is enabled only with ENABLE_QNN=ON on Windows ARM64 and the supported ONNX Runtime QNN package. Its offline generator creates a matrix-specific padded CSR graph and a quantized QDQ model with a manifest binding it to the exact matrix and calibration envelope. CPU EP fallback is disabled. The adapter stages and validates results before modifying caller output.

The opt-in Linux Ethos-U85 adapter is implemented in `ethosu_u85_sparse_spmv_executor.h/.cpp`. It executes a Vela-compiled, matrix-specialized int8 SpMV graph through the mainline DRM backend and binds the graph to the exact canonical CSR matrix and bundle with a Y85CSR1 sidecar. The bounded bundle packer and manifest generator package artifacts and record operator-supplied calibration measurements; they do not compile the Vela graph or perform board calibration. The DRM-enabled Linux build and software-side conformance tests pass. Physical U85 execution, graph correctness, calibration quality and performance still require target-board validation.

A full opt-in NPU-backed Lanczos solver was merged in [PR #154](https://github.com/rakshas-oss/overhauled/pull/154). It routes each CSR SpMV through the selected NPU adapter while retaining deterministic initialization, FP64 alpha/beta reductions, two-pass reorthogonalization and the projected eigensolve on the host. It reuses caller-owned workspaces and recomputes the final Rayleigh quotient and residual with the CPU FP64 reference before reporting convergence. This final check prevents empirical quantization calibration from becoming the correctness authority. Physical U85/HTP execution and performance validation remain outstanding. See [NPU sparse Lanczos](docs/NPU_SPARSE_LANCZOS.md) and [Ethos-U85 bundle format](docs/ETHOSU_U85_BUNDLE.md).


The SYCL adapter also accepts YuKKi-OS placement hints for preferred device
selection and minimum device-memory capacity. It reports device preference
and NUMA placement separately; portable SYCL cannot verify host NUMA affinity,
so advisory NUMA requests fall back and mandatory ones fail closed. This adds
no broker or wire-protocol layer. See the
[SYCL placement contract](docs/MATH_FABRIC.md#yukki-os-placement-hints-for-sycl).
 
## Open-science research publication

Read the [Rakshas-OSS research abstract](https://github.com/rakshas-oss/YuKKi-OS/blob/main/docs/RESEARCH_ABSTRACT.md) for Overhauled’s role in numerical execution and links to the three papers on Zenodo.

This project is part of Aditya Muralidhar's Rakshas-OSS open-science research program. Cite the exact publication version when referencing a specific manuscript.

Latest editions (2 January 2027, CC BY 4.0):

- **Research Program, v1.3** — [10.5281/zenodo.25901301](https://doi.org/10.5281/zenodo.25901301) ([all versions](https://doi.org/10.5281/zenodo.25182194)).
- **Architectural Review and Reproducibility Assessment, v1.2** — [10.5281/zenodo.25901346](https://doi.org/10.5281/zenodo.25901346) ([all versions](https://doi.org/10.5281/zenodo.25461149)).
- **The Conductor and the Fault Lines, v1.1** — [10.5281/zenodo.25901357](https://doi.org/10.5281/zenodo.25901357) ([all versions](https://doi.org/10.5281/zenodo.25621516)) (security, QoS and industrial-control boundaries).

These are open-access research publications, not software-release DOIs, peer-review claims, security audits or evidence of physical hardware/industrial qualification.

See [docs/RESEARCH_PUBLICATION.md](docs/RESEARCH_PUBLICATION.md) for the project-specific research relationship, scope, and citation guidance. Cite the work using the repository's [CITATION.cff](CITATION.cff).

## v1.21.0 authenticated numerical SpMV worker (reference preview)

**Published release pair (2026-12-25 UTC):** [YuKKi-OS v6.32.0](https://github.com/rakshas-oss/YuKKi-OS/releases/tag/v6.32.0) ([`5ec10b38579e`](https://github.com/rakshas-oss/YuKKi-OS/commit/5ec10b38579eb5c47c83b79db16fee99f3a75d2b)) and [Overhauled v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) ([`d92e3b8ad937`](https://github.com/rakshas-oss/overhauled/commit/d92e3b8ad9372a7c6b69c9fffee837399e2124ea)) include the opt-in YSP1 CPU numerical reference from [YuKKi-OS #330](https://github.com/rakshas-oss/YuKKi-OS/pull/330) and [Overhauled #173](https://github.com/rakshas-oss/overhauled/pull/173). Earlier paired conformance tested Overhauled revision [`5e2fd392`](https://github.com/rakshas-oss/overhauled/commit/5e2fd3924931812f5bd52981d989809983473ce0); the v6.32.0 workflow pins merged worker revision [`7002c173`](https://github.com/rakshas-oss/overhauled/commit/7002c1738bc007822d36d6f231cc736a7eeeafac). Source publication does not imply full CI or physical multi-host/accelerator qualification.

The opt-in Linux [YSP1 numerical transport](docs/NUMERICAL_SPMV_TRANSPORT.md) executes bounded row-local CPU sparse matrix-vector multiplication (SpMV) over TLS 1.3 mutual authentication. The YuKKi-OS coordinator owns matrix validation, full-vector aggregation, Lanczos iteration and independent residual checking. This service is separate from the broker and all crawler listeners; GPU/NPU placement, remote preemption, physical multi-node qualification and durable recovery are not implied. [Worker conformance CI](https://github.com/rakshas-oss/overhauled/actions/runs/51740597201) and [paired two-worker process test](https://github.com/rakshas-oss/YuKKi-OS/actions/runs/51741293065) passed. These are not distributed performance measurements.

## Unity SDK (preview)

The independently versioned Unity 2022.3+ package `com.rakshas.overhauled` 0.3.0 provides native CPU Math Fabric vectors, the Unity Job System bridge and opt-in SYCL device-USM sessions. See [installation, usage, and validation instructions](integrations/unity/package/README.md). Explicit transfers and completion ownership remain required; this is neither shared Unity graphics memory nor a core Unity dependency.
