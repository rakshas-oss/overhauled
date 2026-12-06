// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nvlink::media {

enum class Codec : std::uint8_t { H264, H265, AV1, Opus };
enum class MemoryDomain : std::uint8_t { Host, CudaDevice, D3D11, Vaapi };
enum class PixelFormat : std::uint8_t { Nv12, P010, I420, Rgba };

struct VideoSurface {
    MemoryDomain memory = MemoryDomain::Host;
    PixelFormat format = PixelFormat::Nv12;
    std::uintptr_t handle = 0; // Opaque backend-owned surface; never dereferenced here.
    const std::uint8_t* host_data = nullptr;
    std::size_t host_bytes = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t pitch = 0;
    std::uint64_t presentation_time = 0;
};

struct EncoderRequest {
    Codec codec = Codec::H264;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t frame_rate_num = 30;
    std::uint32_t frame_rate_den = 1;
    std::uint32_t bitrate_bits_per_second = 4'000'000;
    bool low_latency = true;
    bool allow_cpu_fallback = false;
};

struct BackendCapabilities {
    Codec codec = Codec::H264;
    MemoryDomain input_memory = MemoryDomain::Host;
    PixelFormat input_format = PixelFormat::Nv12;
    bool hardware = false;
    bool zero_copy = false;
};

struct EncodedAccessUnit {
    Codec codec = Codec::H264;
    std::uint64_t presentation_time = 0;
    bool key_frame = false;
    std::vector<std::uint8_t> bytes;
};

// A backend owns its device/session resources. Implementations must not retain
// caller surfaces after encode() returns unless they explicitly document a fence
// or completion contract in a future API revision.
class EncoderBackend {
public:
    virtual ~EncoderBackend() = default;
    virtual const char* name() const noexcept = 0;
    virtual BackendCapabilities capabilities() const noexcept = 0;
    virtual bool available(std::string* reason) const = 0;
    virtual bool encode(const VideoSurface& surface, EncodedAccessUnit* output,
                        std::string* error) = 0;
};

// Selection is deterministic and does not silently stage/copy GPU surfaces.
// Hardware is preferred; CPU is eligible only when the caller explicitly opts
// into fallback. A backend must match codec, memory domain and pixel format.
EncoderBackend* select_encoder_backend(
    const EncoderRequest& request, const VideoSurface& surface,
    const std::vector<EncoderBackend*>& backends,
    std::string* error);

} // namespace nvlink::media
