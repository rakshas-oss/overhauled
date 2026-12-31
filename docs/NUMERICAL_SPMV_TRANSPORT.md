# YSP1 — authenticated numerical SpMV reference worker

**Status:** opt-in Linux FP64 reference service for the YuKKi-OS distributed
Lanczos coordinator. Not a default broker service, crawler, remote code runner,
or independently qualified production service. CPU is the default; opt-in CUDA integration is a preview pending physical GPU qualification. NPU execution is not enabled.

SpMV means sparse matrix-vector multiplication. CSR (compressed sparse row)
encodes a sparse matrix without explicitly storing all its zero entries.
YuKKi-OS owns planning, global vectors, recurrence, admission and publication;
this worker performs only a bounded row-local multiplication using the existing
Overhauled Math Fabric CPU reference `csr_spmv` or its optional CUDA SpMV primitive.

**Published release pair (2026-12-25 UTC):** [YuKKi-OS v6.32.0](https://github.com/rakshas-oss/YuKKi-OS/releases/tag/v6.32.0) ([`5ec10b38579e`](https://github.com/rakshas-oss/YuKKi-OS/commit/5ec10b38579eb5c47c83b79db16fee99f3a75d2b)) and [Overhauled v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) ([`d92e3b8ad937`](https://github.com/rakshas-oss/overhauled/commit/d92e3b8ad9372a7c6b69c9fffee837399e2124ea)) include the opt-in YSP1 CPU numerical reference from [YuKKi-OS #330](https://github.com/rakshas-oss/YuKKi-OS/pull/330) and [Overhauled #173](https://github.com/rakshas-oss/overhauled/pull/173). Earlier paired conformance tested Overhauled revision [`5e2fd392`](https://github.com/rakshas-oss/overhauled/commit/5e2fd3924931812f5bd52981d989809983473ce0); the v6.32.0 workflow pins merged worker revision [`7002c173`](https://github.com/rakshas-oss/overhauled/commit/7002c1738bc007822d36d6f231cc736a7eeeafac). Source publication does not imply full CI or physical multi-host/accelerator qualification.

Matching [YuKKi-OS coordinator setup](https://github.com/rakshas-oss/YuKKi-OS/blob/d4f773d526f49ecf17a776c2a8e224dfac6606d8/docs/DISTRIBUTED_NUMERICAL_TRANSPORT.md).

## Build and run

```sh
cmake -S . -B build -DENABLE_NUMERICAL_SPMV_HTTP=ON \
  -DENABLE_CUDA=OFF -DBUILD_BROKER=OFF -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=ON
cmake --build build --target numerical_spmv_httpd numerical_spmv_wire_test
ctest --test-dir build --output-on-failure -R '^numerical_spmv_wire_test$'
python3 tests/numerical_spmv_live_test.py build/numerical_spmv_httpd
```

Requires Linux, C++17, Boost headers, OpenSSL 1.1.1+ and an operator-provisioned
TLS certificate chain, server private key, dedicated client CA and SHA-256 leaf
certificate fingerprint for the authorized coordinator. Protect the key file
with OS permissions. Run the service under a dedicated non-privileged account,
behind the deployment's network access policy. No public network exposure is
recommended for this reference worker.

```sh
build/numerical_spmv_httpd 127.0.0.1 19455 node-a server.pem server.key \
  coordinator-ca.pem COORDINATOR_CERTIFICATE_SHA256_HEX
```

For distributed use, bind a reviewed private interface and provision a distinct
server identity and node ID for each worker. Use a numeric bind address.
The peer must pass TLS 1.3 client-certificate verification and the exact pinned
leaf SHA-256 fingerprint, then the request node header must match the worker's
operator-configured identity. No plaintext, HTTP redirect, proxy discovery, TLS
early data, or application-supplied identity fallback. A separate worker
instance is required for a separate coordinator/tenant trust boundary. TLS
does not authorize arbitrary computation beyond this bounded operation.

## Portable CPU and CUDA continuation (unreleased)

Compile with `-DENABLE_CUDA=ON` and a supported CUDA toolkit to link the
existing double-precision device SpMV implementation. Append `cuda-fp64`
to the worker command after the client fingerprint; `cpu-fp64` or no
argument selects CPU. The chosen backend must pass a small rectangular
FP64 startup probe before binding a port. A CUDA-less build, missing GPU,
unsupported profile (including NPU), failed probe or device error never
silently falls back to CPU.

For explicit profiles the authenticated coordinator sends exactly one
`X-Yukki-Numerical-Backend: cpu-fp64` or `cuda-fp64` header. The listener
rejects a different or duplicated profile before reading the body, and
returns its actual selected profile on success. CUDA requires the header.
Only CPU accepts an absent request header for old coordinator compatibility.
The YSP1 binary layout and request SHA-256 remain unchanged. The TLS-protected
profile is a claim by the trusted worker, not hardware attestation.
The CUDA operator must provision sufficient GPU memory and control visible
devices (for example using CUDA_VISIBLE_DEVICES). No process-level CUDA
context memory guarantee is made.

This is stateless row-shard continuation, not device-handle migration.
Each request allocates bounded temporary device buffers, transfers the shard
and vector, and copies the FP64 output back. No persistent GPU allocation
or implicit fallback is introduced. Normal FP64 rounding may differ between
CPU and CUDA. YuKKi-OS still independently verifies the final residual.
Existing approximate/quantized NPU adapters are intentionally excluded until
a suitable numerical error contract is qualified.

## Wire contract

One POST per authenticated HTTP/1.1 connection to
`/v1/numerical/spmv`, content type `application/octet-stream`,
one Content-Length, header `X-Yukki-Numerical-Node`. No content encoding,
chunked transfer, or Expect header. One connection at a time, OS backlog 8,
30-second absolute connection I/O deadline. Worker is stateless: it retains no
uploaded shard, job, vector, session handle or result after replying. An admitted
CPU multiplication is bounded but not remotely preempted.

All wire integers and binary64 (IEEE-754 double precision) fields are big-endian.
The 80-byte header:

| Offset | Field |
|---:|---|
| 0 | 4-byte magic YSP1 |
| 4 | kind: 1 request, 2 result; next 3 bytes zero |
| 8 | 16-byte nonzero attempt UUID |
| 24 | 32-byte nonzero SHA-256 digest of canonical full YCSR1 matrix |
| 56 | u32 round (0..64) |
| 60 | u16 partition ID (0..63), u16 reserved zero |
| 64 | u32 global vector length |
| 68 | u32 first global row |
| 72 | u32 local row count |
| 76 | u32 local nonzero count |

Request body after header: local row offsets as `(local_rows+1) × u32`
(rebased to zero), `nnz × u32` global column indices, `nnz × f64` values,
and `global_rows × f64` input. Rows and columns are canonical (strictly
increasing column indices per row); all numbers must be finite.
The shard may be rectangular; the coordinator verifies full symmetry.
Rows 2..4096 at coordinator, at most 1,000,000 nonzeros for the full matrix,
64 partitions, 64 iterations. The service has an exact input size ceiling
of 80 + (4096+1)×4 + 1,000,000×12 + 4096×8 bytes, before parsing or allocation.
The result echoes the header except kind 2, appends SHA-256 of the entire
request bytes, then exactly local_rows finite binary64 values. A malformed
request or numeric overflow never produces a successful result. Invalid headers
or authentication are rejected/closed; invalid bounded bodies receive HTTP 400.
The full matrix digest is verified only by the coordinator, not by a shard
worker. These are identity fences, not proof of correct remote computation.

## Qualification

[Worker codec and TLS CI](https://github.com/rakshas-oss/overhauled/actions/runs/51740597201) passed on `5e2fd392`. The [paired Rust–C++ workflow](https://github.com/rakshas-oss/YuKKi-OS/actions/runs/51741293065) passed with two real TLS worker processes on loopback, not two physical hosts. No benchmark of distributed latency or throughput was recorded.

The C++ test pins a shared golden request digest and verifies output and
malformed/truncated/non-finite/duplicate-index rejection. The live test creates
ephemeral certificates, checks TLS acceptance and rejection of missing and
unbound certificates and wrong node identity, and verifies the same worker
remains usable after rejection. The paired YuKKi-OS CI additionally launches
two worker processes and runs the real Rust coordinator against them.

This path intentionally re-sends CSR shards and full vectors for each round,
rather than introducing a persistent remote allocator or implicit broker
admission. The HTTP worker is serial; CUDA remains opt-in; independent real-host,
heterogeneous accelerator, memory pressure, throughput and production security
qualification are outstanding. A disconnect/cancellation does not preempt
already-admitted backend work; retry is a fresh bounded attempt with no durable
checkpoint. No BRK1/BRK2/NXR1/WSM1 identities or crawler defaults change.
