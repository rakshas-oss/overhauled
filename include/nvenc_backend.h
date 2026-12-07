// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors
#pragma once

#include "media_codec_adapter.h"

#include <cstdint>
#include <memory>
#include <string>

namespace nvlink::media {

struct NvencOptions {
    // Borrowed CUDA context. The caller owns it and must keep it alive until
    // the backend is destroyed. A zero context is rejected.
    std::uintptr_t cuda_context = 0;
    Codec codec = Codec::H264;
    PixelFormat pixel_format = PixelFormat::Nv12;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t frame_rate_num = 30;
    std::uint32_t frame_rate_den = 1;
    std::uint32_t bitrate_bits_per_second = 4'000'000;
    std::uint32_t max_in_flight = 1;
    std::uint32_t max_output_bytes = 64U * 1024U * 1024U;
};

// Available only when Overhauled is built with ENABLE_NVENC=ON and the
// NVIDIA Video Codec SDK headers/library are installed. The initial backend
// deliberately uses synchronous low-latency submission with one bounded
// in-flight frame; a future asynchronous API must add explicit completion
// fences before allowing caller surfaces to outlive encode().
#ifdef OVERHAULED_HAS_NVENC
std::unique_ptr<EncoderBackend> create_nvenc_backend(
    const NvencOptions& options, std::string* error = nullptr);
#endif

} // namespace nvlink::media
