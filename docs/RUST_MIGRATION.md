# Overhauled Rust migration

Baseline: main commit `25f43b9bd757856d696414d80c26e47e8f36be44`, release v1.21.0.
Merged implementation: [PR #176](https://github.com/rakshas-oss/overhauled/pull/176),
[main commit `5f31c6284170`](https://github.com/rakshas-oss/overhauled/commit/5f31c62841709a03d337fbe8dd9556a8decb8391).
The [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) latest GitHub source release (2026-12-26 UTC, [`ae105ffe9455`](https://github.com/rakshas-oss/overhauled/commit/ae105ffe94553cb239c0b3da108550ad0cc47ea8)) is not a stable Rust cutover; see [versioning](VERSIONING.md#v1220-rust-migration-preview).
The destination is a Rust-first broker with existing hardware-native CUDA,
SYCL, TensorRT, QNN, Ethos-U85, NVENC and Unity integration retained through
explicit narrow bindings. The default C++ runtime from v1.21.0 remains intact.
No claim of full parity, faster execution, a 2.0 release or physical hardware
qualification is made by this experimental milestone.

## Current implementation

- `rust/` is a dependency-free Rust crate. The broker-side BRK1 request
  and response codecs, BRK2 request decoder and response encoder use
  the existing framing, field identities, timeout, UTF-8, placement,
  duplicate and field-count rules. BRK1 strings are byte strings to preserve
  legacy wire acceptance. Unknown optional BRK2 fields are skipped without
  allocation and still count toward the 4096-field bound.
- BRK request decoding borrows the input; its C ABI exposes caller-owned
  slices. The optional Linux C++ integration builds the Rust static archive
  and uses it to parse accepted BRK1/BRK2 requests. The C++ bridge builds
  the same existing request object: no new intermediate payload copy.
  Rejected requests use the reference parser only to obtain diagnostics;
  Rust rejection is always fail-closed. C++ response encoding is unchanged.
- Native Rust request/byte admission is wired into the broker under
  `ENABLE_RUST_PORTABLE_RUNTIME`. The existing C++ completion guard owns
  each matching charge through queued and active work; the ABI allocates
  only one budget object, never a per-request Rust lease.
- Math Fabric add/subtract/Hadamard/scale and L2 norm use Rust under the
  same option. Caller buffers stay native; exact aliasing and uninitialized
  output storage are supported without staging. Rust also implements
  canonical CSR and optional symmetry validation, NXR1 encode/decode,
  and pairwise online statistics observe/merge/snapshot. Native public
  C++ signatures and accumulator layout remain unchanged. The bounded CPU
  Lanczos reference also runs its deterministic seed,
  recurrence, two-pass reorthogonalization, projected Jacobi solve and
  residual evaluation in Rust. Native validation, dot and SpMV callbacks
  preserve existing extended-precision behavior. Matrix multiplication and
  other extended-precision reductions retain native kernels. Capability matching
  is implemented
  in Rust but the production C++ selector remains unchanged.
- Rust selects the immutable eligible CPU-group lane using the existing
  affinity/modulo and preferred-node policy. OS threads, queue ownership,
  elastic execution and verified pinning remain C++. The candidate node IDs
  are cached once at initialization, not allocated per request.
- MED1 and YKRF framed headers and borrowed decode paths, plus RTP packet
  decoding, use Rust under the portable option. C++ retains RTP encoding,
  RTCP reports, bounded reassembly state and codec/device execution.
- Existing wire corpus, C++ tests, Rust tests and a differential ABI harness
  are the qualification gate. Native Rust tests target Linux, Windows and
  macOS; the opt-in C++ bridge is currently Linux/static/native-build only.

## Verification evidence (2026-12-26)

- [PR Rust parity](https://github.com/rakshas-oss/overhauled/actions/runs/52006369133): Linux and Windows formatting/Clippy and 21 tests each in debug and release; Linux C++ reference and Rust-enabled configurations both passed 29 regressions and an installed consumer.
- [Corrected Unity SYCL workflow](https://github.com/rakshas-oss/overhauled/actions/runs/52007221440): compilation and two runnable tests passed; the physical-device test was skipped.
- The [merged revision](https://github.com/rakshas-oss/overhauled/commit/5f31c62841709a03d337fbe8dd9556a8decb8391) and the release-preparation revision have separate CI runs. Do not treat the PR checks as proof of exact-tag qualification.
- macOS tests, paired interoperability of the preview, release throughput/latency comparison and real devices remain qualification gates. The experimental C ABI is not a supported stable public interface. No new runtime dependency is required for the normal C++ build.

## Reproduce

```sh
cd rust
cargo fmt --check
cargo clippy --locked --all-targets -- -D warnings
cargo test --locked
cd ..
cmake -S . -B build-rust -DENABLE_CUDA=OFF -DBUILD_TESTING=ON \
  -DENABLE_RUST_CORE_PARITY=ON -DENABLE_RUST_BROKER_DECODER=OFF -DENABLE_RUST_PORTABLE_RUNTIME=OFF
cmake --build build-rust --parallel
ctest --test-dir build-rust --output-on-failure
cmake -S . -B build-rust-on -DENABLE_CUDA=OFF -DBUILD_TESTING=ON \
  -DENABLE_RUST_CORE_PARITY=ON -DENABLE_RUST_BROKER_DECODER=ON -DENABLE_RUST_PORTABLE_RUNTIME=ON
cmake --build build-rust-on --parallel
ctest --test-dir build-rust-on --output-on-failure
```

The OFF build compares legacy C++ and Rust decoders independently; the ON
build exercises the Rust request path through existing broker regressions.
No existing CI checks are removed or disabled. Cargo is not required for
the standard CMake build.

## Full migration order and exit criteria

| Gate | Work | Required verification |
| --- | --- | --- |
| 1 | BRK/ADI and numerical wire codecs; native core | Byte parity, legacy diagnostics, full directive and malformed-body conformance, FFI and platform tests |
| 2 | Broker service, bounded worker queues, topology and NUMA lease APIs | Class isolation, EDF/FIFO, elastic caps, admission and cancellation; baseline throughput/latency; Linux/Windows exact page-residency semantics; no macOS false locality claims |
| 3 | Math Fabric, sparse CSR/Lanczos, statistics, partitions and residuals | Differential numerical tests; preserve platform-specific extended-precision behavior, workspace bounds, deterministic tie-breaking and no partial output on error |
| 4 | Native adapter bindings | Real CUDA/NVLink, SYCL, TensorRT, QNN, Ethos-U85 and NVENC device tests, no implicit staging, fallback and cancellation; preserve Unity native consumer interfaces |
| 5 | Media, context, authenticated transport and crawler frontier | Wire and mTLS tenant/worker parity; preserve the separate three YuKKi-OS crawler roles; no new scheduler hop |
| 6 | WASM handoff, sandbox and supervision | Artifact authentication, platform containment, quotas, cancellation and teardown, actual Wasmtime/WasmEdge compatibility |
| 7 | Cutover and packaging | Existing C++ public API/ABI consumer, Unity, CMake/Conan/vcpkg, Rust distribution and paired YuKKi interop gates, rollback and release review |

The order is dependency-driven. Some gates can be qualified independently, but
no C++ implementation should be removed before its replacement is qualified.
A Rust `f64` multiply-accumulate is not a substitute for all C++ `long double`
accumulation paths; retain reference implementations until tested.
Do not change NXR1/BRK identities, security boundaries, scheduling semantics or
physical hardware claims solely because the implementation language changes.

## Baseline source inventory

Every C++/CUDA translation unit in the baseline is accounted for below.
The opt-in BRK/NXR codecs, admission budget, portable vector operations,
CSR validation, statistics, CPU Lanczos orchestration and projected Jacobi eigensolver, lane selection, MED1/YKRF codecs and RTP packet
validation execute in Rust. The remaining portions of
these translation units and the other units remain native C++/CUDA. The native hardware kernels are intended to stay in their
vendor toolchains as needed, not be rewritten into unqualified generic kernels.

### Broker protocol and server

- `src/adi_server.cpp`
- `src/brk2_protocol.cpp`
- `src/broker_protocol.cpp`
- `src/broker_server.cpp`
- `src/broker_server_main.cpp`
- `src/broker_service.cpp`
- `src/gpu_runtime_server.cpp`

### Worker admission and placement

- `src/worker_scheduler.cpp`
- `src/worker_topology.cpp`
- `src/numa_payload_arena.cpp`
- `src/nvlink_placement.cpp`

### CPU and sparse numerical algorithms

- `src/math_fabric.cpp`
- `src/multivariate_stats.cpp`
- `src/sparse_eigen.cpp`
- `src/sparse_fabric.cpp`
- `src/sparse_lanczos.cpp`
- `src/sparse_lanczos_multi.cpp`
- `src/sparse_lanczos_partition.cpp`
- `src/sparse_lanczos_npu.cpp`
- `src/sparse_lanczos_npu_solver.cpp`

### Native hardware kernels and adapters

- `src/sparse_eigen_cuda.cu`
- `src/sparse_eigen_cuda_stub.cpp`
- `src/sparse_lanczos_cuda.cu`
- `src/sparse_lanczos_cuda_stub.cpp`
- `src/sparse_lanczos_multi_cuda.cu`
- `src/sparse_lanczos_multi_cuda_stub.cpp`
- `src/sparse_lanczos_multi_spmv.cu`
- `src/sparse_lanczos_multi_spmv_stub.cpp`
- `src/sycl_backend.cpp`
- `src/ethosu_u85_drm_executor.cpp`
- `src/ethosu_u85_sparse_spmv_executor.cpp`
- `src/qnn_inference_executor.cpp`
- `src/qnn_sparse_spmv_executor.cpp`
- `src/nvenc_backend.cpp`

### Crawler and contextual coordination

- `src/chaos_runtime_observation_adapter.cpp`
- `src/crawl_fabric.cpp`
- `src/crawl_fabric_http_server.cpp`
- `src/crawl_frontier.cpp`
- `src/crawl_frontier_httpd.cpp`
- `src/crawl_frontierd.cpp`
- `src/crawl_worker_dispatch.cpp`
- `src/crawler_metrics.cpp`

### Media, geospatial and distributed numerical wire

- `src/geospatial_frame.cpp`
- `src/media_codec_adapter.cpp`
- `src/media_stream.cpp`
- `src/rtp_transport.cpp`
- `src/numerical_spmv_httpd.cpp`
- `src/numerical_spmv_wire.cpp`

### WASM execution and artifact handoff

- `src/wasm_composition.cpp`
- `src/wasm_handoff_executor.cpp`
- `src/wasm_handoff_http_server.cpp`
- `src/wasm_handoff_httpd.cpp`
- `src/wasm_handoff_receiver.cpp`
- `src/wasm_handoff_runtime_bridge.cpp`
- `src/wasm_sandbox.cpp`
- `src/wasm_worker_supervisor.cpp`
- `src/wasmedge_runtime.cpp`
