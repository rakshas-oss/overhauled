# Media codec adaptation and accelerator boundary

This layer is an encoder-backend selection contract, not a codec implementation.
It is intentionally separate from RTP packet framing, YKRF/1 reassembly,
broker scheduling and the media worker path.

## Current scope

- Describes H.264, H.265, AV1 and Opus codec identities. The current frame API
  accepts video surfaces; Opus audio-frame submission is not implemented yet.
- Describes host, CUDA-device, D3D11 and VAAPI surface domains.
- Validates encoder dimensions, frame-rate and bitrate inputs, pixel-format layout,
  row pitch, host-buffer extent and opaque device handles before backend choice.
- Selects only a backend matching codec, memory domain and pixel format.
- Prefers hardware backends and prefers zero-copy hardware when otherwise
  equivalent.
- Requires explicit opt-in before selecting a CPU fallback.
- Rejects device surfaces when no compatible device backend exists; it never
  silently copies device memory to host memory.

The API passes opaque device handles through unchanged. It does not own CUDA,
D3D11 or VAAPI objects, and it does not claim that a backend is available merely
because a device handle exists.

## RTP integration boundary

An encoder produces a codec access unit. A codec-specific RTP packetizer must
then turn that access unit into standards-compliant payloads (for example,
H.264/H.265/AV1/Opus payload formats) using the negotiated RTP payload type,
clock rate and packetization mode. The generic YKRF/1 envelope remains a
project-specific complete-frame transport and must not be mislabeled as a
standard codec payload.

The current target does not yet include concrete NVENC, VAAPI, VideoToolbox,
Media Foundation or software codec implementations. This PR establishes the
capability, input-validation and selection boundary only. Concrete backends,
codec-specific packetizers, decode support, asynchronous fences and RTCP
feedback-driven bitrate adaptation remain subsequent work.

## Performance and safety rules

- Keep device-resident frames device-resident from capture through encoding.
- Do not add a broker hop, scheduler queue or mandatory staging copy.
- Select a backend before allocating per-frame resources.
- Keep CPU fallback opt-in and only use it for operations declared safe by the
  caller.
- Bound backend-owned queues and in-flight surfaces in each concrete backend.
- Measure end-to-end capture-to-RTP p50/p95/p99 latency and transfer bytes;
  encoder-only throughput is insufficient.

## Build and test

The adapter is a small CPU-only contract library. It does not require a CUDA
compiler or vendor SDK and does not alter the existing CUDA build option.

```sh
cmake -S . -B build -DBUILD_TESTING=ON -DBUILD_BROKER=OFF -DENABLE_CUDA=OFF
cmake --build build --target media_codec_adapter_test --parallel
ctest --test-dir build --output-on-failure -R '^media_codec_adapter_test$'
```
