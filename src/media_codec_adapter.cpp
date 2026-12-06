// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors
#include "media_codec_adapter.h"

namespace nvlink::media {

EncoderBackend* select_encoder_backend(
    const EncoderRequest& request, const VideoSurface& surface,
    const std::vector<EncoderBackend*>& backends, std::string* error) {
    if (surface.width == 0 || surface.height == 0
        || surface.width != request.width || surface.height != request.height) {
        if (error != nullptr) *error = "media surface dimensions do not match encoder request";
        return nullptr;
    }
    if (surface.memory == MemoryDomain::Host && surface.host_data == nullptr) {
        if (error != nullptr) *error = "host media surface has no data";
        return nullptr;
    }
    if (surface.memory != MemoryDomain::Host && surface.handle == 0) {
        if (error != nullptr) *error = "device media surface has no opaque handle";
        return nullptr;
    }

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
