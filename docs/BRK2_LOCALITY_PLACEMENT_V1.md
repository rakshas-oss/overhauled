# BRK2 Locality Placement Extension v1

Status: implemented cross-repository codec contract (Overhauled PR #67; YuKKi-OS PR #155). Overhauled now has a bounded, reusable Linux payload arena backend for the generic compute path. It applies the process-allowed memory policy to page-aligned arena mappings, copies only explicitly placed payloads into leased slots, and queries the resident pages before reporting `honored`. CPU affinity alone is never treated as evidence of memory placement. Other typed payload paths and platforms without a verifiable backend continue to report fallback for `prefer` and reject mandatory `bind`/`interleave`.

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
- Windows and macOS currently have no enabled allocator-level verifier in this backend. They use the same explicit fallback/rejection behavior; no cross-platform placement guarantee is implied.

The page residency check is an allocator verification at placement time. It is not a promise that the operating system will never migrate pages later, nor does it place caller-owned datasets, WASM linear memory, accelerator staging buffers, GPU VRAM, or NPU memory.

## Opt-in NUMA hardware validation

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

This is the first verified backend slice, not complete cross-platform NUMA qualification. Additional platform backends and typed-payload consumers must independently allocate, consume, and verify the exact memory they claim to place. No backend may report `honored` from CPU affinity, a requested node hint, or a successful policy-setting call alone.


## Platform behavior and qualification matrix

The BRK2 field 14/field 13 contract is portable. The current allocator
backend is not. Each platform must return a truthful placement result for the
exact memory consumed by the selected handler:

| Platform | Current implementation | Result contract |
|---|---|---|
| Linux | Bounded reusable page-aligned arenas for the generic compute payload; applies `MPOL_BIND`/`MPOL_INTERLEAVE` before first touch and verifies every touched page with `move_pages` | `honored` only when page residency matches the requested receiver-local policy. Any policy, quota, allocation or verification failure falls back for `prefer` and rejects mandatory modes. |
| Windows / MSVC | No allocator-level BRK2 payload placement backend or page-residency verifier is wired in this release candidate | `prefer` returns `allocator_unavailable` fallback; `bind` and `interleave` reject. CPU affinity, processor groups, topology discovery or an allocation hint alone cannot yield `honored`. |
| macOS | No supported allocator-plus-residency-verification backend is wired in this release candidate | `prefer` returns `allocator_unavailable` fallback; `bind` and `interleave` reject. Thread placement or a preferred CPU set is not proof of local memory placement. |

The Windows and macOS paths are deliberate unsupported/fallback behavior,
not Linux emulation. Portable tests must assert fallback/rejection and must
ensure mandatory placement never silently degrades to an ordinary allocation.
A future backend must enforce the policy on the exact allocation consumed by
the handler, verify actual page residency through supported OS facilities,
and add native adversarial tests for denied policy, invalid node, quota,
allocation, verification and cleanup failures before reporting `honored`.

The initial arena backend is also limited to the generic BRK2 compute payload.
NXR1, MED1 and WSM1 typed handlers use `unsupported_scope` fallback/rejection
because they do not consume the arena buffer. The first implementation leases
the full payload: a smaller `max_bytes` results in `size_limit` fallback or
rejection rather than partial-range placement. Caller-owned datasets, crawler
buffers, WASM linear memory, accelerator staging, GPU VRAM and NPU memory are
outside this contract. Requests without field 14 retain the original path
without arena initialization or payload copying.
