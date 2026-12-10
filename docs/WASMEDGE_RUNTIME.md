# Optional WasmEdge runtime adapter

Overhauled can optionally build a WasmEdge C API adapter alongside the existing
Wasmtime composition runtime. Wasmtime remains the established default and
this feature is OFF unless explicitly requested.

## Build

Install the WasmEdge 0.18.1 development package (headers and library), then:

```sh
cmake -S . -B build-wasmedge \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_BROKER=ON \
  -DBUILD_TESTING=ON \
  -DENABLE_CUDA=OFF \
  -DENABLE_WASMEDGE_RUNTIME=ON \
  -DWASMEDGE_ROOT=/opt/wasmedge
cmake --build build-wasmedge --parallel
ctest --test-dir build-wasmedge --output-on-failure -R wasmedge_runtime_test
```

The adapter is separately gated from `ENABLE_WASM_RUNTIME`; enabling one
runtime does not replace, disable, or change the other. No WasmEdge dependency
is required by the default build.

## Current adapter contract

`nvlink::wasm::WasmEdgeRuntime` currently provides bounded core-Wasm module
validation and a deliberately narrow exported-function ABI, `() -> i32`.
Each validation or invocation creates and destroys its own VM. The adapter
does not register WASI, WASI-NN, filesystem, network, process, or arbitrary
native plugins. It applies per-memory-instance page and call-stack limits and
rejects empty or oversized module buffers.

This first integration is an optional execution primitive, not yet a
replacement for `WasmCompositionRuntime` or the authenticated handoff bridge.
It does not provide module-to-module composition, fuel/deadline interruption,
per-tenant scheduling, process-level isolation, or a broker/YuKKi-OS runtime
selection protocol. Do not route untrusted multi-tenant code through it as a
complete sandbox. Use the existing supervised process boundary for hostile
workloads until runtime interruption and isolation are independently verified.

## WASI-NN and accelerator boundary

WasmEdge WASI-NN is intentionally not enabled by this adapter. Its backends
are native plugins with their own dependency, platform, and packaging matrix.
In particular, official prebuilt distributions select one WASI-NN backend per
installation; source builds can combine selected backends. A follow-up should
integrate WASI-NN through Overhauled's accelerator dispatch and explicit
capability negotiation, not expose plugin loading directly to guests.

YuKKi-OS continues to own workload semantics, node/NUMA placement and runtime
policy. Overhauled owns local execution resources and accelerator dispatch.
BRK1, BRK2 and WSM1 are unchanged by this optional backend.
