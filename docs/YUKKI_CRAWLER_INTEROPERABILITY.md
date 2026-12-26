# YuKKi-OS crawler interoperability boundary

This document defines Overhauled's role alongside the three distinct YuKKi-OS crawler systems: the NUMA-aware crawler, the production network-asset WASM HTTP crawler, and the Chaos Crawler.

The Overhauled 1.22.0 [Rust migration preview](RUST_MIGRATION.md) does not migrate the crawler frontier or change any of the three crawler roles, fetch authority, lease semantics or Chaos Engine scheduling policies. Rust lane selection and portable numerical components are local execution details, not a new crawler pathway.

**Core rule:** Overhauled provides specific coordination and computational services through explicit contracts. It is not the owner or replacement of any YuKKi-OS crawler. Shared infrastructure does not merge crawler identity, policy, scheduling semantics, or worker lifecycle.

## 1. Three distinct YuKKi-OS systems

| YuKKi-OS system | Primary responsibility | Overhauled relationship |
|---|---|---|
| NUMA-aware crawler | Crawler-side locality advice, bounded admission and page-buffer placement evidence | May consume existing execution placement hints/results where explicitly integrated. Overhauled's broker arena is a separate allocation domain; its verification does not prove placement of YuKKi page buffers, Tokio tasks, WASM linear memory, datasets or VRAM. |
| Production network-asset WASM HTTP crawler | URL/source policy, DNS validation, robots, HTTP fetch, extraction and optional worker-local WASM processing | Overhauled optionally coordinates URL leases through `crawl-fabric/1`. It does not fetch URLs or receive HTML/page bodies. |
| Chaos Crawler | Structured observation processing, Chaos scheduling semantics, sparse workload construction and solver orchestration intent | Overhauled Math Fabric supplies supported numerical kernels and CPU/GPU/NPU solver backends for explicitly submitted, validated workloads. It does not discover sources or fetch pages. |

These are logical subsystem boundaries, not a requirement for separate processes or duplicated infrastructure.

## 2. Existing crawl-fabric contract: URL coordination only

The opt-in `crawl-fabric/1` service is a bounded URL-frontier coordination contract.

**Overhauled owns:**
- URL metadata admission and canonicalization within the coordinator's contract;
- deduplication and bounded pending/in-flight/unique state;
- hostname lease pacing, lease fencing, renewal, completion and expiry;
- bounded retry and reassignment behavior;
- the coordinator's mTLS service and tenant/worker identity checks.

**YuKKi-OS workers own:**
- URL/source policy and validation;
- DNS pinning, robots enforcement and HTTP requests;
- page-body storage and page-memory handling;
- YCR1 extraction and optional YCE1 worker-local WASM processing;
- page content and processor input/output.

The coordinator receives bounded URL and lease metadata, not HTML, page bodies, WASM payloads, credentials or numerical matrices. Distributed mode is opt-in and in-memory; lease expiry can cause at-least-once work. It is not durable exactly-once execution. The ordinary local crawler path remains independent of the coordinator.

**Do not repurpose crawl-fabric leases for numerical partitions.** URL ownership and numerical work have different immutability, memory, retry, aggregation and cancellation requirements.

## 3. Chaos Crawler and Math Fabric boundary

YuKKi-OS owns structured observation meaning, source provenance, dataset policy, Chaos Engine tie-breaking and its opt-in sparse adapter. The `crawler_sparse::build_gram_csr` primitive converts bounded schema-v1 numeric observations into canonical symmetric CSR. It is not an HTTP client, HTML parser, or automatic submission path.

Overhauled owns the numerical APIs and backend behavior it implements:
- validated CPU reference sparse operations and Lanczos;
- optional CUDA-resident and multi-GPU sparse execution APIs;
- bounded NPU SpMV adapters with backend-specific limitations;
- device memory budgets, synchronization, cancellation/cleanup and solver telemetry.

A handoff should contain a validated, bounded CSR representation (or an explicitly versioned artifact reference), content digest, dimensions/index/scalar types, symmetry/validation status, solver configuration, deadline/cancellation intent and memory ceilings. Results should report actual backend/device, convergence, residual, iterations, resource use, transfer costs where measured, and fallback/rejection status.

The current YuKKi-OS/Overhauled Chaos benchmark validates a hermetic admitted-observation fixture through CSR construction and the Overhauled CPU Lanczos solver. It does not demonstrate live HTTP crawling, remote frontier execution, numerical partition transport, or physical GPU/NPU execution. CUDA compilation or a skipped hardware test must not be described as physical accelerator qualification.

The separately validated [YSP1 numerical worker](NUMERICAL_SPMV_TRANSPORT.md)
is an opt-in CPU reference, not an extension of the URL frontier. **Published release pair (2026-12-25 UTC):** [YuKKi-OS v6.32.0](https://github.com/rakshas-oss/YuKKi-OS/releases/tag/v6.32.0) ([`5ec10b38579e`](https://github.com/rakshas-oss/YuKKi-OS/commit/5ec10b38579eb5c47c83b79db16fee99f3a75d2b)) and [Overhauled v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) ([`d92e3b8ad937`](https://github.com/rakshas-oss/overhauled/commit/d92e3b8ad9372a7c6b69c9fffee837399e2124ea)) include the opt-in YSP1 CPU numerical reference from [YuKKi-OS #330](https://github.com/rakshas-oss/YuKKi-OS/pull/330) and [Overhauled #173](https://github.com/rakshas-oss/overhauled/pull/173). Earlier paired conformance tested Overhauled revision [`5e2fd392`](https://github.com/rakshas-oss/overhauled/commit/5e2fd3924931812f5bd52981d989809983473ce0); the v6.32.0 workflow pins merged worker revision [`7002c173`](https://github.com/rakshas-oss/overhauled/commit/7002c1738bc007822d36d6f231cc736a7eeeafac). Source publication does not imply full CI or physical multi-host/accelerator qualification.
The [paired numerical test](https://github.com/rakshas-oss/YuKKi-OS/actions/runs/51741293065) runs a real coordinator and two TLS worker
processes on loopback. It verifies an eigenpair independently but does not
demonstrate live source crawling, physical multi-host scaling or GPU/NPU
execution. No crawler invokes this service by default.

## 4. NUMA and accelerator placement are separate concerns

YuKKi-OS may express workload intent through existing bounded worker directives and optional NUMA hints. Overhauled reports only the placement/backend outcomes its own allocator and execution path can verify.

Do not conflate:
- YuKKi crawler page-buffer placement with Overhauled generic broker payload-arena placement;
- logical affinity with OS thread pinning;
- preferred NUMA node with verified page residency/locality;
- host-memory locality with GPU VRAM or NPU memory placement;
- accelerator availability with successful execution.

A broker placement result does not attest to memory outside the broker-owned allocation domain. Preserve explicit unknown, rejected, fallback and residency-only states.

## 5. Interoperability recommendations

1. Keep the existing `crawl-fabric/1` contract dedicated to URL metadata and leases.
2. Keep HTTP policy, fetching, extraction and WASM page processing on YuKKi-OS workers.
3. Keep the NUMA-aware crawler's placement/admission behavior separate from Chaos Engine scheduling and numerical solver selection.
4. Let Chaos Crawler consume only explicit, validated structured datasets; do not silently convert arbitrary page bodies to matrices.
5. Submit numerical workloads through the existing Math Fabric APIs only when the caller explicitly chooses that path. Do not introduce a hidden broker hop into crawler hot paths.
6. Preserve CPU reference behavior and explicit no-fallback semantics. Accelerator selection must be evidence-based and report the backend actually used.
7. Use the separate opt-in YSP1 numerical reference for bounded CSR/vector transfer, authenticated identity, coordinator-owned reductions and fresh-attempt restart. Production admission, persistent shards, remote preemption, device loss, reassignment and durable recovery require independent qualification; do not extend URL leases by analogy.
8. Add contract tests before implementation changes: URL metadata must not carry page bodies; numerical jobs must not carry URL lease state; placement telemetry must not overclaim memory domains; and the three crawler lifecycles must remain independently testable.

## 6. Performance and safety guardrails

- No page-body transfer to Overhauled for crawl scheduling.
- No mandatory broker, solver, GPU or NPU dependency for ordinary crawling.
- No global scheduler or shared lock spanning all three crawler systems.
- No production private-address bypass or weakened DNS/SSRF policy for tests.
- No guest network capability added to WASM processors as a shortcut.
- No automatic CPU/GPU/NPU dispatch threshold without representative crossover benchmarks.
- Keep worker counts, queues, leases, buffers, parser limits, WASM budgets and solver workspaces bounded.
- Measure total cost, including queueing, transfers, synchronization, cleanup and validation.

## 7. Ownership map

| Change requested | Owning repository/subsystem |
|---|---|
| URL policy, HTTP fetch, robots, HTML extraction, worker-local WASM | YuKKi-OS production network-asset crawler |
| Crawler page-buffer NUMA advice/verification | YuKKi-OS NUMA-aware crawler |
| Observation schema, Chaos tie semantics, CSR construction, dataset provenance | YuKKi-OS Chaos Crawler |
| CPU/GPU/NPU sparse kernels and solver backend correctness | Overhauled Math Fabric |
| URL lease coordinator implementation and mTLS frontier service | Overhauled crawl-fabric |
| Cross-repository compatibility and boundary regression tests | Both repositories, with each side testing its own contract |

See the [YuKKi-OS crawler systems boundary guide](https://github.com/rakshas-oss/YuKKi-OS/blob/main/docs/CRAWLER_SYSTEMS_BOUNDARIES.md), [Overhauled crawl-fabric contract](CRAWL_FABRIC_V1.md), and [Math Fabric](MATH_FABRIC.md).


## 4A. Chaos runtime observation contract

The shared `chaos-runtime-observation/v1` document reports the backend actually
used, execution outcome, bounded capability flags, qualified placement evidence,
and normalized measured costs. Overhauled owns the truthfulness of execution
observations; YuKKi-OS owns hard candidate eligibility and Chaos scheduling.
The schema and conformance fixture live at
[`protocol/chaos-runtime-observation-v1.schema.json`](../protocol/chaos-runtime-observation-v1.schema.json)
and [`tests/fixtures/interop/chaos-runtime-observation-v1.json`](../tests/fixtures/interop/chaos-runtime-observation-v1.json).

A reported NUMA node is accepted only with verified worker-affinity evidence.
Page-residency and residency-only observations are distinct and do not imply
worker affinity. Failed, fallback and rejected executions are not ranking
samples. The contract is not a BRK1/BRK2 extension and does not authorize an
automatic accelerator dispatch threshold. See [Chaos runtime telemetry](CHAOS_RUNTIME_TELEMETRY.md).
