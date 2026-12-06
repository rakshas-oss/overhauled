// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors
#include "media_codec_adapter.h"

#include <limits>

namespace nvlink::media {
namespace {

bool validate_surface(const VideoSurface& surface, std::string* error) {
    const auto fail = [error](const char* message) {
        if (error != nullptr) *error = message;
        return false;
    };
    if (surface.width == 0 || surface.height == 0
        || surface.width > 16384 || surface.height > 16384)
        return fail("media surface dimensions are outside the supported bounds");

    std::size_t row_bytes = 0;
    switch (surface.format) {
    case PixelFormat::Nv12:
    case PixelFormat::I420:
        if ((surface.width & 1U) != 0 || (surface.height & 1U) != 0)
            return fail("4:2:0 media surfaces require even dimensions");
        row_bytes = surface.width;
        break;
    case PixelFormat::P010:
        if ((surface.width & 1U) != 0 || (surface.height & 1U) != 0)
            return fail("4:2:0 media surfaces require even dimensions");
        row_bytes = static_cast<std::size_t>(surface.width) * 2U;
        break;
    case PixelFormat::Rgba:
        row_bytes = static_cast<std::size_t>(surface.width) * 4U;
        break;
    default:
        return fail("unsupported media pixel format");
    }

    if (surface.pitch < row_bytes)
        return fail("media surface pitch is smaller than its visible row");

    const auto pitch = static_cast<std::size_t>(surface.pitch);
    const auto height = static_cast<std::size_t>(surface.height);
    if (pitch > std::numeric_limits<std::size_t>::max() / height)
        return fail("media surface storage size overflows size_t");
    std::size_t required = pitch * height;
    if (surface.format == PixelFormat::Nv12 || surface.format == PixelFormat::P010) {
        const auto chroma_rows = height / 2U;
        if (pitch > (std::numeric_limits<std::size_t>::max() - required) / chroma_rows)
            return fail("media surface storage size overflows size_t");
        required += pitch * chroma_rows;
    } else if (surface.format == PixelFormat::I420) {
        const auto chroma_pitch = (pitch + 1U) / 2U;
        const auto chroma_rows = height / 2U;
        if (chroma_pitch > (std::numeric_limits<std::size_t>::max() - required)
                               / (chroma_rows * 2U))
            return fail("media surface storage size overflows size_t");
        required += chroma_pitch * chroma_rows * 2U;
    }

    switch (surface.memory) {
    case MemoryDomain::Host:
        if (surface.host_data == nullptr)
            return fail("host media surface has no data");
        if (surface.host_bytes < required)
            return fail("host media surface buffer is smaller than its declared layout");
        break;
    case MemoryDomain::CudaDevice:
    case MemoryDomain::D3D11:
    case MemoryDomain::Vaapi:
        if (surface.handle == 0)
            return fail("device media surface has no opaque handle");
        break;
    default:
        return fail("unsupported media surface memory domain");
    }
    return true;
}

} // namespace

EncoderBackend* select_encoder_backend(
    const EncoderRequest& request, const VideoSurface& surface,
    const std::vector<EncoderBackend*>& backends, std::string* error) {
    if (error != nullptr) error->clear();
    if (request.width == 0 || request.height == 0
        || request.width > 16384 || request.height > 16384
        || request.frame_rate_num == 0 || request.frame_rate_den == 0
        || request.bitrate_bits_per_second == 0) {
        if (error != nullptr) *error = "encoder request has invalid dimensions, frame rate or bitrate";
        return nullptr;
    }
    if (surface.width != request.width || surface.height != request.height) {
        if (error != nullptr) *error = "media surface dimensions do not match encoder request";
        return nullptr;
    }
    if (!validate_surface(surface, error)) return nullptr;

    EncoderBackend* hardware = nullptr;
    EncoderBackend* cpu = nullptr;
    for (auto* backend : backends) {
        if (backend == nullptr) continue;
        const auto caps = backend->capabilities();
        if (caps.codec != request.codec || caps.input_memory != surface.memory
            || caps.input_format != surface.format) continue;
        std::string unavailable;
        if (!backend->available(&unavailable)) continue;
        if (caps.hardware) {
            if (hardware == nullptr || (caps.zero_copy
                && !hardware->capabilities().zero_copy)) hardware = backend;
        } else if (cpu == nullptr) {
            cpu = backend;
        }
    }
    if (hardware != nullptr) return hardware;
    if (surface.memory != MemoryDomain::Host) {
        if (error != nullptr) *error = "no compatible hardware backend; implicit device-to-host copies are disabled";
        return nullptr;
    }
    if (request.allow_cpu_fallback && cpu != nullptr) return cpu;
    if (error != nullptr) *error = "no compatible hardware encoder and CPU fallback was not enabled";
    return nullptr;
}

} // namespace nvlink::media
