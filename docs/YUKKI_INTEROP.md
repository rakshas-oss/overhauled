# YuKKi-OS interoperability

> **Plain-language guide:** Interoperability connects separately versioned components through shared message rules, not shared authorization. The glossary explains the protocol labels. See the [glossary of abbreviations and terms](GLOSSARY.md).

This guide records the Overhauled-facing contract for YuKKi-OS and other control-plane clients. YuKKi-OS remains the control plane; Overhauled owns placement and execution. There is no direct source dependency between the projects.

## Rust migration preview

Overhauled v1.22.0, the latest GitHub source release, includes an experimental opt-in Rust core ([migration guide](RUST_MIGRATION.md)). It retains the C++ broker listener, existing response encoders, BRK/WSM/NXR/MED identities, TLS handoff boundaries and YuKKi-OS control-plane ownership. The native Linux static build can opt into borrowed request decoding and portable execution components without changing the client protocol or requiring a new YuKKi-OS version. The pinned YSP1 release pair below remains the reproducible reference; paired qualification of the v1.22.0 Rust path is separate.

## Transport and protocol selection

The broker accepts TCP frames with a 4-byte unsigned big-endian body-length prefix. The frame body is selected by its magic: BRK1/v1 or BRK2/v2. Both may be used on the same listener. The client must send the desired binary format; the server does not negotiate it through JSON HELLO messages.

YuKKi-OS's generic JSON broker client is a different protocol and must not be pointed at the Overhauled C++ broker. Use the YuKKi GPU adapter's BRK1/BRK2 client and WSM1 task/lifecycle payloads for this service.

- [BRK1/BRK2 wire protocol](BROKER_PROTOCOL.md)
- [BRK2 cross-language conformance](BRK2_CONFORMANCE_V1.md)
- [Executable BRK1/BRK2 conformance corpus](BRK_CONFORMANCE_V1.md)
- [WASM task and lifecycle payloads](WASM_INTEROP.md)

## Authenticated WASM handoff (separate from BRK)

YuKKi-OS `MtlsHandoffTransport` connects to Overhauled's optional TLS 1.3
HTTPS ingress at `/v1/wasm-handoff/prepare`,
`/v1/wasm-handoff/chunks`, and `/v1/wasm-handoff/activate`. Enable the
listener with `BUILD_BROKER=ON`, `ENABLE_WASM_HANDOFF=ON`, and
`ENABLE_WASM_HANDOFF_HTTP=ON`. Each client leaf-certificate fingerprint is
bound to one tenant and an exact Ed25519 deployment-sender identity; the
receiver separately verifies publisher provenance, audience, expiry, replay
and artifact digests.

This is an artifact-deployment service, not a replacement for BRK transport.
The BRK1/BRK2 listener remains raw TCP and still requires a trusted network or
its own authenticated proxy. The standalone Linux `wasm_handoff_httpd`
bootstrap can validate and receive handoff requests but has no runtime
activation callback. The optional replay journal persists consumed nonces,
not staged artifact bytes or active runtime state. See
[WASM_HANDOFF_MTLS_HTTP.md](WASM_HANDOFF_MTLS_HTTP.md).

## Authenticated numerical worker (YSP1; separate from BRK)

**Published release pair (2026-12-25 UTC):** [YuKKi-OS v6.32.0](https://github.com/rakshas-oss/YuKKi-OS/releases/tag/v6.32.0) ([`5ec10b38579e`](https://github.com/rakshas-oss/YuKKi-OS/commit/5ec10b38579eb5c47c83b79db16fee99f3a75d2b)) and [Overhauled v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) ([`d92e3b8ad937`](https://github.com/rakshas-oss/overhauled/commit/d92e3b8ad9372a7c6b69c9fffee837399e2124ea)) include the opt-in YSP1 CPU numerical reference from [YuKKi-OS #330](https://github.com/rakshas-oss/YuKKi-OS/pull/330) and [Overhauled #173](https://github.com/rakshas-oss/overhauled/pull/173). Earlier paired conformance tested Overhauled revision [`5e2fd392`](https://github.com/rakshas-oss/overhauled/commit/5e2fd3924931812f5bd52981d989809983473ce0); the v6.32.0 workflow pins merged worker revision [`7002c173`](https://github.com/rakshas-oss/overhauled/commit/7002c1738bc007822d36d6f231cc736a7eeeafac). Source publication does not imply full CI or physical multi-host/accelerator qualification.

The reference implementation uses a central coordinator to send full vectors and row-local compressed sparse row (CSR) shards sequentially to mutually authenticated TLS 1.3 CPU workers. It gathers complete rounds, performs global reductions and Lanczos iteration, verifies the final residual against the original matrix locally, and supports cooperative cancellation, absolute deadlines and fresh-attempt restart. It does not remotely preempt admitted CPU work or implement durable checkpoints, reassignment, persistent device-resident shards or peer halo exchange.

See the [worker build and wire guide](NUMERICAL_SPMV_TRANSPORT.md) and the [pinned coordinator guide](https://github.com/rakshas-oss/YuKKi-OS/blob/d4f773d526f49ecf17a776c2a8e224dfac6606d8/docs/DISTRIBUTED_NUMERICAL_TRANSPORT.md). The service has independent trust configuration; neither mesh authorization nor broker or crawler leases imply numerical-worker authorization. Ordinary BRK, WASM and crawler protocols are unchanged.

## Crawler and guest-network ownership

YuKKi-OS performs crawler HTTP/HTTPS fetching in its native host after URL,
DNS, robots, redirect, pacing and byte checks. Its YCR1 extractor and YCE1
page processor do not receive sockets, WASI or credentials. Overhauled does
not proxy crawler requests or give guest code network access; its optional
`crawler_metrics` component receives normalized numeric observations only.

## Distributed crawler scheduling

The optional Overhauled `crawl_frontierd` daemon can coordinate multiple
YuKKi crawler workers over TLS 1.3 mTLS. A worker's client certificate is
bound to its tenant and worker ID. The shared frontier leases normalized
allowlisted URLs, deduplicates discovered links across workers, applies
hostname-wide lease spacing, and reassigns expired or retryable work with
fencing tokens. YuKKi workers retain DNS pinning, public-address rejection,
robots policy, byte/time limits, HTTP fetching and local YCR1 WASM extraction.
The coordinator never fetches or receives page HTML.

Build and run instructions, endpoint contracts, limits and restart behavior
are in [Distributed crawler frontier](CRAWL_FRONTIER.md) and the paired
[YuKKi-OS crawler documentation](https://github.com/rakshas-oss/YuKKi-OS/blob/main/docs/WASM_CRAWLER.md#distributed-crawl-workers).

This is separate from the BRK compute path. It does not change the BRK1/BRK2
wire contract or automatically submit every crawled page to CPU/GPU/NPU
execution. The ordinary single-node YuKKi crawler path remains unchanged.

## BRK2 backend selection

BRK2 request field 10, `device_preference`, is optional and accepts `cpu`, `gpu`, or `npu`; unknown values are rejected. The broker uses the preference during backend dispatch. An explicit `gpu` preference bypasses the automatic minimum-byte offload heuristic, but it does not bypass forced-CPU mode, exact-CPU/verification policy, or GPU availability. Without an explicit GPU preference, the configured data-parallel byte/FLOP thresholds continue to apply. BRK2 response field 7, `backend`, reports the selected/executing backend (`cpu`, `gpu`, or `npu`) so a client can verify the outcome instead of interpreting its request as proof of hardware execution.

A request that asks for NPU does not guarantee that an NPU executor is available or selected. CPU fallback remains governed by the request's fallback-safety policy. `--npu-simulated` installs a CPU-emulated executor for CI and conformance testing; it is not a hardware acceleration path.

## Ethos-U85 physical execution

The real Ethos-U85 execution path is an opt-in Linux mainline DRM backend. It uses the upstream `DRM_IOCTL_ETHOSU_*` UAPI and a Vela-generated `YU85BND1` bundle describing the command stream, memory regions, signed-int8 tensors, and quantization parameters.

```sh
cmake -S . -B build \
  -DENABLE_ETHOSU_DRM=ON \
  -DENABLE_CUDA=OFF \
  -DENABLE_TENSORRT=OFF \
  -DBUILD_BROKER=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./build/broker_server 9090 --npu-ethosu-bundle model.yu85
```

Optionally pin the DRM node with `--ethosu-device /dev/dri/renderD128`. The bundle format and runtime requirements are in [ETHOSU_U85_BUNDLE.md](ETHOSU_U85_BUNDLE.md).

Compilation and CPU simulator tests do not prove physical execution. Hardware qualification requires a kernel exposing the mainline Ethos-U DRM UAPI, a bundle compatible with the target board, correct input/output quantization, and a successful inference on that board. YuKKi-OS's `src/drivers/ethosu85_async.rs` is an orphaned placeholder, not a DRM driver.

## Browser-WASM benchmark path (separate from WSM1)

YuKKi-OS also provides an optional standalone benchmark client that runs the
compiled spatial module locally in Node's WebAssembly runtime and sends
host-prepared multivariate numeric records to this broker as ordinary BRK2
inference requests. This is separate from the production YuKKi GPU adapter
described above: it does not require YUKKI_GPU_ADAPTER_ENABLED, does not wrap
the requests in WSM1, and does not send Wasm bytecode to Overhauled.

After building the browser module and starting a CPU-only broker from this
repository on a trusted local endpoint, run from the YuKKi-OS repository root:

~~~sh
node browser-wasm/bench/run.mjs --quick --broker-host 127.0.0.1 --broker-port 9090 --broker-device cpu --output browser-wasm-brk2.json
~~~

The report checks BRK2 request/task correlation, status, actual backend,
selected-GPU consistency, result bounds, and deterministic CPU output. It
reports backend counts, selected GPU IDs, fallback requests, and request
latency. With no broker host configured, this is a local WASM benchmark only.
The live path is a broker round-trip qualification, not a browser-rendering,
WSM1 guest-compilation, streaming, NUMA-scheduling, or physical accelerator
test. Keep the unauthenticated broker listener on loopback or behind a
separately secured trusted boundary.


## Validation and security boundary

Both language implementations run the shared BRK conformance corpus; YuKKi-OS's live interoperability workflow exercises a real CPU-only C++ broker over TCP. Such tests establish protocol and software behavior, not physical NPU qualification.

The broker protocol is not an authentication or encryption layer. Use a trusted network or independently secured proxy. The protocol does not provide JSON handshake negotiation or remote cancellation; closing a client socket does not guarantee preemption of work already running. Explicit task timeouts are limited to `1..=300000` ms. Configure client frame and payload limits no higher than the broker's `ProtocolLimits`.


## YuKKi broker service discovery

YuKKi-OS can advertise an Overhauled endpoint with `YUKKI_BROKER_ENDPOINT=host:port`; optional `YUKKI_BROKER_CAPABILITIES` supplies coarse labels such as `cpu,gpu,npu`. Its authenticated peer mesh relays versioned, lease-based broker service records. The record carries service/node IDs, endpoint, BRK1/BRK2 versions, coarse capabilities, frame limit, lease timestamps and a bounded hop count. See [YUKKI_BROKER_DISCOVERY.md](YUKKI_BROKER_DISCOVERY.md).

The current mechanism is bootstrap-relayed gossip, not Kademlia DHT routing, and does not make the C++ broker a direct DHT participant. Discovery is not authorization. BRK1/BRK2 remain unauthenticated; advertise only a trusted private endpoint or one behind an independently authenticated mTLS proxy. Overhauled retains authority over local CPU-group/NUMA placement and actual device dispatch.


## BRK2 locality: Linux, Windows and macOS

BRK2 request field 14 communicates intent. Response field 13 is the
receiver's allocator result; if it is absent, placement is unknown/not applied.
The receiver interprets node IDs in its own allowed-memory-node namespace.
The extension does not negotiate topology or translate node IDs between hosts.

The first implementation is Linux-only and applies to the generic compute
payload. It uses bounded page-aligned arenas, applies the memory policy before
first touch, and checks every page of the exact active lease with `move_pages`.
The full payload is leased as a single allocation, so a `max_bytes` limit
smaller than the payload results in fallback/rejection, not partial placement.
NXR1, MED1 and WSM1 typed payloads remain unsupported scope.

**Windows/MSVC:** no allocator-level payload placement and page-residency
verification backend is currently connected. `prefer` reports
`allocator_unavailable` fallback; mandatory `bind`/`interleave` rejects.
Processor groups, thread affinity and NUMA topology discovery alone cannot
prove where payload pages reside.

**macOS:** no supported allocator-plus-residency-verification backend is
currently connected. `prefer` reports fallback; mandatory placement rejects.
A preferred CPU set or thread placement is not a memory-locality guarantee.
These are intentional fail-closed semantics, not missing success telemetry.
A future platform implementation must verify the exact allocation consumed
by the broker and add native adversarial tests before reporting `honored`.
See [BRK2 locality placement](BRK2_LOCALITY_PLACEMENT_V1.md).
