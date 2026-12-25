# NVENC hardware encoder

> **Plain-language guide:** NVENC is NVIDIA’s dedicated video encoder on compatible devices. CUDA is its parallel computing platform; neither name means every graphics device is supported. See the [glossary of abbreviations and terms](GLOSSARY.md).

The optional NVENC backend is one implementation of the generic
`EncoderBackend` contract. It does not make the media adapter CUDA-only and
does not change RTP packetization, broker scheduling or YuKKi-OS placement.

## Build

Install the CUDA toolkit/driver development files and NVIDIA Video Codec SDK.
Configure with:

```sh
cmake -S . -B build -DENABLE_CUDA=ON -DENABLE_NVENC=ON
cmake --build build --target media_codec_adapter --parallel
```

The default remains `ENABLE_NVENC=OFF`; CPU-only and non-NVIDIA builds do not
include NVENC headers or link its library. NVENC requires the CUDA driver API
and a compatible NVIDIA driver/GPU at runtime.

## Current backend contract

- H.264 and H.265 encoding from CUDA-device NV12 or P010 pitch-linear surfaces.
- Uses a caller-owned CUDA context, passed as an opaque integer-sized handle.
  The context must remain alive for the backend lifetime.
- Low-latency tuning, CBR, no B-frame reordering and synchronous output
  completion. This deliberately limits the initial in-flight count to one.
- Encoded access units are copied into the existing host-owned output vector.
  Input frames are not copied to host memory.
- Input registration/mapping and teardown occur within each encode call, so
  caller-owned device surfaces are not retained after return.
- Unsupported codecs, pixel formats, memory domains and invalid surfaces fail
  closed. CPU fallback remains a separate explicit selection decision.

## Scope boundaries

This is an initial functional backend, not a universal media stack. AV1,
D3D11-native input, CUDA-array input, persistent registration pools,
multi-frame asynchronous submission, runtime reconfiguration, decoder
integration and RTCP-driven rate control are not implemented here. Persistent
registration and a bounded completion-fence API should precede increasing
in-flight depth; do not cache caller handles without a lifetime contract.

Other vendors/backends remain separate implementations behind
`EncoderBackend` (for example VAAPI, VideoToolbox, Media Foundation and
future accelerator paths). No scheduler or broker hop is added to the frame
submission path.

## Runtime requirements

A successful build does not prove NVENC hardware is present. Backend creation
opens an NVENC session and fails with a diagnostic if the driver, device,
codec or session is unavailable. Hardware CI must run on a compatible NVIDIA
GPU; generic CI should validate the CPU-only configuration and ensure the
optional backend remains isolated.
