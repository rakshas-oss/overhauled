# BRK2 Locality Placement Extension v1

Status: implemented cross-repository codec contract (Overhauled PR #67; YuKKi-OS PR #155), with the Linux allocator foundation merged in PR #113 and Windows/macOS follow-up under PR #115. Overhauled uses bounded, reusable Linux and Windows payload arenas for the generic compute path and verifies actual page placement before reporting `honored`. Windows uses `VirtualAllocExNuma` plus per-page `QueryWorkingSetEx`; macOS has an anonymous `mmap` arena with `mincore` residency verification only, so it never reports NUMA locality as honored. Typed payload consumers remain outside this scope. The arena is created only for explicit generic-compute placement; WSM1 and Wasmtime composition do not initialize it.

## Ownership and trust boundary

YuKKi-OS owns workload placement policy and decides whether locality is preferred or mandatory. Overhauled owns broker-local execution and the allocation of broker-owned request-payload memory. Overhauled may report placement as honoured only after the allocator responsible for that exact allocation confirms success.

A placement request is intent, never authority. It cannot widen the broker process cpuset, bypass memory quotas, expose raw topology, or override local admission policy. The broker validates all remote node hints against its own allowed memory policy.

## Compatibility and versioning

The BRK2 envelope remains major version 2, schema IDs remain request=1 and response=2, and existing fields 1–13 are unchanged. This extension adds optional request field 14 and optional response field 13. The nested extension has its own version field, initially 1.

- Prefer MUST use a non-critical outer field. Older peers may ignore it; the client must treat a missing placement result as unknown/not applied, never as success.
- Bind and interleave MUST use a critical outer field. An older peer that does not understand field 14 rejects it using the existing unknown-critical-field rule; it must not silently ignore a mandatory constraint.
- A peer that understands field 14 but cannot satisfy a mandatory request returns broker status Rejected with a placement result explaining why.
- Unknown optional nested fields may be ignored. Unknown critical nested fields and duplicate singular nested fields reject the extension.

This does not add JSON HELLO negotiation, transport authentication, or a second discovery system. A capability advertisement is advisory only; actual processing is authoritative.

## Request field 14: placement intent

Outer TLV: field ID 14, wire type Nested (11), critical flag selected as above.

The nested value is a sequence of standard 8-byte BRK2 TLV headers and values:

| Nested field | Wire type | Required | Meaning |
|---|---|---:|---|
| 1 | U16 | yes | Extension version; exactly 1 |
| 2 | U8 | yes | Scope; 1 = broker_request_payload |
| 3 | U8 | yes | Mode; 1 = prefer, 2 = bind, 3 = interleave |
| 4 | U32 | conditional | Preferred/bound NUMA node; required for prefer and bind, absent for interleave |
| 5 | U64 | yes | Maximum bytes subject to this request; nonzero and no greater than decoded payload size |

V1 intentionally scopes placement to the broker-owned request-payload copy. It does not claim placement of YuKKi-OS WASM linear memory, caller-owned datasets, accelerator staging buffers, GPU VRAM, or NPU memory. These allocations have different owners and need separately scoped contracts.

Prefer permits a safe local fallback. Bind requires the specified node or rejection. Interleave requests distribution across the allocator's eligible local NUMA nodes; it does not expose a node list or CPU mask.

The node identifier is opaque within the sender's negotiated locality domain. It is not a CPU ID, cpuset, or globally meaningful machine identifier. If the receiver cannot establish a compatible locality domain, it rejects bind; for prefer, it may fall back and report that result.

## Response field 13: placement result

Outer TLV: field ID 13, wire type Nested (11), non-critical. It is present only when field 14 was supplied and processed.

Nested fields:

| Nested field | Wire type | Required | Meaning |
|---|---|---:|---|
| 1 | U16 | yes | Extension version; exactly 1 |
| 2 | U8 | yes | Scope; 1 = broker_request_payload |
| 3 | U8 | yes | Result; 1 = honored, 2 = rejected, 3 = fallback |
| 4 | U32 | conditional | Applied NUMA node; present only when a single node was actually applied |
| 5 | U16 | conditional | Reason code; required for rejected/fallback |

Reason codes: 1 unsupported_scope, 2 unsupported_mode, 3 locality_domain_mismatch, 4 node_unavailable, 5 process_policy_denied, 6 memory_quota, 7 allocator_unavailable, 8 size_limit, 9 placement_failed.

Never report honored merely because a worker thread was pinned to a NUMA node. The result must reflect allocator-level success for the exact requested allocation. For interleave, omit field 4. For fallback, include a reason. For rejection, broker task status is Rejected.

If field 14 is absent, field 13 is absent. If a legacy peer ignores an optional prefer field, field 13 is absent and the client records the result as unknown, not honoured.

## Bounds and validation

- Bound the nested value and every inner TLV by existing BRK2 frame/payload limits.
- Accept exactly one outer field 14 and at most one each of nested fields 1–5.
- Reject zero or over-payload max_bytes, invalid enums, invalid conditional node presence, unsupported extension versions, malformed nested TLVs, and duplicate singular fields.
- Apply a strict local cap before allocator calls; never allocate based only on peer-provided max_bytes.
- Validate node IDs against the receiver's allowed memory policy and process constraints.
- Never serialize raw CPU masks, machine topology, physical addresses, or allocator handles.

## Required conformance cases

Rust and C++ runners must share vectors for: optional prefer accepted by an old peer as unknown optional; critical bind rejected by an old peer; v1 prefer/bind/interleave decoded identically; unknown optional nested field accepted; unknown critical nested field rejected; duplicate nested singular field rejected; invalid scope/mode/node combinations rejected; zero/oversized max_bytes rejected; honored/fallback/rejected response decoding; absent result treated as unknown; and mandatory placement failure correlated to the original request ID.

## Current Overhauled allocator behavior

The first allocator implementation is intentionally scoped to the generic broker compute payload:

- Linux lazily reserves bounded virtual arenas on the first explicit placement request, for each process-allowed node and, when at least two nodes are available, a separate interleave arena. Services that never use field 14 perform no NUMA setup syscalls or arena copies. Arena capacity is capped by `BrokerServiceConfig::numa_payload_arena_bytes_per_node` and `numa_payload_arena_bytes_total` (defaults: 4 MiB per arena and 16 MiB total).
- Arena slots are page-aligned, page-exclusive, reusable, and held by an RAII lease for the duration of `BrokerService::handle_request`. The lease is released back to the bounded free list after execution.
- For explicit placement only, the full payload is copied into the selected arena slot. The generic compute decoder reads from that slot. Because v1 allocates the entire broker payload as one page-aligned lease, a `max_bytes` value smaller than the full payload currently yields `size_limit` fallback for `prefer` or rejection for mandatory modes. Requests without field 14 retain their existing vector-backed path and do not reserve or copy into an arena.
- Linux applies `MPOL_BIND` or `MPOL_INTERLEAVE` to the arena mapping before pages are faulted in. After copying, `move_pages` queries every page in the lease. Bind/prefer is honored only when every page reports the requested receiver-local node. Interleave is honored only when all pages are in the allowed arena node set and at least two distinct nodes are observed.
- Interleave requires at least two process-allowed nodes and a payload spanning at least two pages. Any quota, policy, allocation, or verification failure becomes a fallback for `prefer` or a rejection for mandatory `bind`/`interleave`.
- The request node number is interpreted as a receiver-local NUMA node ID and must be in the broker process's allowed memory-node set. This slice does not add a topology-discovery handshake or translate remote topology identifiers.
- NXR1, MED1, and WSM1 typed paths are not yet wired to read from the arena. They return `unsupported_scope` for `prefer` and are rejected for mandatory placement rather than reporting success against a copy their consumers do not use.
- Windows uses `VirtualAllocExNuma` for node-local arena mappings and `QueryWorkingSetEx` to verify the reported physical node for every page. `bind` is honored only if every page reports the requested node. `interleave` is implemented as page-aligned 64 KiB stripes allocated across the process-visible nodes; each stripe is independently verified, and the lease is segmented so the consumer reads the exact placed bytes. Windows reports fallback/rejection on any allocation or query mismatch.
- macOS uses a bounded anonymous `mmap` arena and `mincore` to verify that every page is currently resident after the copy. macOS has no public API in this backend to bind a page to a NUMA node or query its node ID, so `prefer` returns `fallback/node_unavailable` and mandatory `bind`/`interleave` are rejected. `mincore` is only a point-in-time residency snapshot; it is not NUMA locality proof or a pinning guarantee.
- The allocator object itself is created lazily only when an explicit field 14 arrives for the generic compute path. Requests without field 14, and WSM1 task/lifecycle/prepare/drain/release/query requests, do not construct or call it. The Wasmtime compile, composition, instantiation, and supervised execution paths stay independent.

The page residency check is an allocator verification at placement time. It is not a promise that the operating system will never migrate pages later, nor does it place caller-owned datasets, WASM linear memory, accelerator staging buffers, GPU VRAM, or NPU memory.

## Native platform validation

Windows MSVC and macOS compile and execute `numa_payload_arena_platform_test` through `.github/workflows/numa-platform-backends.yml`. The Windows test discovers the first memory-bearing NUMA node exposed by the runner, verifies bind placement against that node, checks released-slot reuse, and validates segmented interleave when at least two memory nodes are available. The macOS test requires a resident-page snapshot, checks that `prefer` remains a `node_unavailable` fallback, and checks that mandatory node placement rejects.

## Opt-in Linux NUMA hardware validation

The regular portable test suite accepts explicit fallback/rejection when the runner cannot verify NUMA policy or page residency. A Linux NUMA-capable runner can execute the strict positive-path test with:

```sh
cmake -S . -B build-numa \
  -DBUILD_BROKER=ON \
  -DBUILD_TESTING=ON \
  -DENABLE_NUMA_HARDWARE_TESTS=ON
cmake --build build-numa --target numa_payload_arena_hardware_test
ctest --test-dir build-numa -R numa_payload_arena_hardware_test --output-on-failure
```

This opt-in test requires `get_mempolicy`, `mbind`, and `move_pages` to be permitted. It fails unless a bind allocation is physically verified on an allowed node, the released slot is reused, and (when at least two nodes are allowed) interleave is verified across at least two distinct nodes. It is intentionally not enabled on generic CI runners that may expose only one NUMA node or restrict the residency-query syscall.

## Implementation boundary

This is a generic-payload backend across Linux and Windows, plus a residency-verified non-NUMA fallback on macOS; it is not a claim that macOS can bind pages to NUMA nodes. Typed-payload consumers must independently allocate, consume, and verify the exact memory they claim to place. No backend may report `honored` from CPU affinity, a requested node hint, or a successful policy-setting call alone.
