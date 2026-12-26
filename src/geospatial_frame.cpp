// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#include "geospatial_frame.h"
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
#include "overhauled_core.h"
#include <array>
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <arpa/inet.h>
#endif

#include <cmath>
#include <cstring>
#include <limits>

namespace nvlink::geospatial {
namespace {

// Canonical NXR1 v1 layout: 13-byte prefix, six f64 vector fields,
// fluidity/drag as f32, divergence as f64, then a u32 payload length.
constexpr std::size_t kHeaderBytes = sizeof(uint32_t) + sizeof(uint8_t) + sizeof(uint64_t);
constexpr std::size_t kDoubleFieldCount = 7;
constexpr std::size_t kFloatFieldCount = 2;
constexpr std::size_t kFieldsBytes = kDoubleFieldCount * sizeof(uint64_t) +
                                     kFloatFieldCount * sizeof(uint32_t);
constexpr std::size_t kPayloadLenBytes = sizeof(uint32_t);
constexpr std::size_t kFixedFrameBytes = kHeaderBytes + kFieldsBytes + kPayloadLenBytes;
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
bool rust_nxr_error(uint32_t code, std::string* error, bool encoding) {
    if (error) {
        switch (code) {
            case 1: *error = "NXR1 frame truncated"; break;
            case 2: *error = "invalid NXR1 magic"; break;
            case 3: *error = "unsupported NXR1 version"; break;
            case 4: *error = "geospatial frame contains a non-finite number"; break;
            case 5: *error = encoding ? "geospatial frame payload exceeds maximum length"
                                      : "geospatial frame payload exceeds configured limit"; break;
            case 6: *error = "geospatial frame contains trailing bytes"; break;
            default: *error = "invalid Rust NXR1 output"; break;
        }
    }
    return false;
}
#endif

uint64_t host_to_be64(uint64_t value) noexcept {
    if (htonl(1U) == 1U) return value; // Native big-endian.
    const uint64_t high = static_cast<uint64_t>(htonl(static_cast<uint32_t>(value >> 32)));
    const uint64_t low = static_cast<uint64_t>(htonl(static_cast<uint32_t>(value & 0xffffffffULL)));
    return (low << 32) | high;
}

uint64_t be64_to_host(uint64_t value) noexcept {
    if (htonl(1U) == 1U) return value; // Native big-endian.
    const uint64_t high = static_cast<uint64_t>(ntohl(static_cast<uint32_t>(value >> 32)));
    const uint64_t low = static_cast<uint64_t>(ntohl(static_cast<uint32_t>(value & 0xffffffffULL)));
    return (low << 32) | high;
}

void append_bytes(std::vector<uint8_t>* out, const void* data, std::size_t size) {
    const auto* ptr = static_cast<const uint8_t*>(data);
    out->insert(out->end(), ptr, ptr + size);
}

bool append_double(std::vector<uint8_t>* out, double value, std::string* error) {
    if (!std::isfinite(value)) {
        if (error != nullptr) *error = "geospatial frame contains a non-finite number";
        return false;
    }
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint64_t be = host_to_be64(bits);
    append_bytes(out, &be, sizeof(be));
    return true;
}

bool append_float(std::vector<uint8_t>* out, float value, std::string* error) {
    if (!std::isfinite(value)) {
        if (error != nullptr) *error = "geospatial frame contains a non-finite number";
        return false;
    }
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t be = htonl(bits);
    append_bytes(out, &be, sizeof(be));
    return true;
}

bool take(std::size_t need, std::size_t size, std::size_t* offset, std::string* error) {
    if (*offset > size || need > size - *offset) {
        if (error != nullptr) {
            *error = "NXR1 frame truncated";
        }
        return false;
    }
    return true;
}

bool read_double(const std::vector<uint8_t>& bytes, std::size_t* offset, double* out, std::string* error) {
    if (!take(sizeof(uint64_t), bytes.size(), offset, error)) return false;
    uint64_t be = 0;
    std::memcpy(&be, bytes.data() + *offset, sizeof(be));
    *offset += sizeof(be);
    const uint64_t bits = be64_to_host(be);
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    if (!std::isfinite(value)) {
        if (error != nullptr) *error = "geospatial frame contains a non-finite number";
        return false;
    }
    *out = value;
    return true;
}

bool read_float(const std::vector<uint8_t>& bytes, std::size_t* offset, float* out, std::string* error) {
    if (!take(sizeof(uint32_t), bytes.size(), offset, error)) return false;
    uint32_t be = 0;
    std::memcpy(&be, bytes.data() + *offset, sizeof(be));
    *offset += sizeof(be);
    const uint32_t bits = ntohl(be);
    float value = 0.0F;
    std::memcpy(&value, &bits, sizeof(value));
    if (!std::isfinite(value)) {
        if (error != nullptr) *error = "geospatial frame contains a non-finite number";
        return false;
    }
    *out = value;
    return true;
}

} // namespace

bool encode_nxr1_frame(const GeospatialFrame& frame,
                       std::vector<uint8_t>* out,
                       std::string* error,
                       std::size_t max_payload_bytes) {
    if (out == nullptr) {
        if (error != nullptr) {
            *error = "output buffer pointer must not be null";
        }
        return false;
    }
    if (frame.payload.size() > max_payload_bytes ||
        frame.payload.size() > std::numeric_limits<uint32_t>::max()) {
        if (error != nullptr) {
            *error = "geospatial frame payload exceeds maximum length";
        }
        return false;
    }

#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    {
        const OhCoreNxrFields fields{frame.seq_id,
            {frame.latitude, frame.longitude, frame.altitude,
             frame.velocity_x, frame.velocity_y, frame.velocity_z},
            frame.divergence, frame.fluidity, frame.drag};
        std::array<uint8_t, kFixedFrameBytes> header{};
        const auto status = overhauled_core_nxr_header_v1(&fields, frame.payload.size(),
            max_payload_bytes, header.data());
        if (status != 0) return rust_nxr_error(status, error, true);
        if (frame.payload.size() > std::numeric_limits<std::size_t>::max() - header.size())
            return rust_nxr_error(5, error, true);
        std::vector<uint8_t> encoded;
        encoded.reserve(header.size() + frame.payload.size());
        encoded.insert(encoded.end(), header.begin(), header.end());
        encoded.insert(encoded.end(), frame.payload.begin(), frame.payload.end());
        *out = std::move(encoded);
        return true;
    }
#endif
    std::vector<uint8_t> frame_bytes;
    frame_bytes.reserve(kFixedFrameBytes + frame.payload.size());

    const uint32_t magic_be = htonl(NXR1_MAGIC);
    const uint8_t version = NXR1_VERSION;
    const uint64_t seq_id_be = host_to_be64(frame.seq_id);
    append_bytes(&frame_bytes, &magic_be, sizeof(magic_be));
    append_bytes(&frame_bytes, &version, sizeof(version));
    append_bytes(&frame_bytes, &seq_id_be, sizeof(seq_id_be));

    const double* const vector_fields[] = {
        &frame.latitude, &frame.longitude, &frame.altitude,
        &frame.velocity_x, &frame.velocity_y, &frame.velocity_z,
    };
    for (const double* field : vector_fields) {
        if (!append_double(&frame_bytes, *field, error)) return false;
    }
    if (!append_float(&frame_bytes, frame.fluidity, error) ||
        !append_float(&frame_bytes, frame.drag, error) ||
        !append_double(&frame_bytes, frame.divergence, error)) return false;

    const uint32_t payload_len_be = htonl(static_cast<uint32_t>(frame.payload.size()));
    append_bytes(&frame_bytes, &payload_len_be, sizeof(payload_len_be));
    append_bytes(&frame_bytes, frame.payload.data(), frame.payload.size());

    *out = std::move(frame_bytes);
    return true;
}

bool decode_nxr1_frame(const std::vector<uint8_t>& bytes,
                       GeospatialFrame* out,
                       std::string* error,
                       std::size_t max_payload_bytes) {
    if (out == nullptr) {
        if (error != nullptr) {
            *error = "output frame pointer must not be null";
        }
        return false;
    }

#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    {
        OhCoreNxrFields fields{};
        const auto status = overhauled_core_nxr_decode_v1(bytes.data(), bytes.size(),
            max_payload_bytes, &fields);
        if (status != 0) return rust_nxr_error(status, error, false);
        GeospatialFrame frame;
        frame.seq_id = fields.seq_id;
        frame.latitude = fields.vector[0]; frame.longitude = fields.vector[1];
        frame.altitude = fields.vector[2]; frame.velocity_x = fields.vector[3];
        frame.velocity_y = fields.vector[4]; frame.velocity_z = fields.vector[5];
        frame.fluidity = fields.fluidity; frame.drag = fields.drag;
        frame.divergence = fields.divergence;
        frame.payload.assign(bytes.begin() + kFixedFrameBytes, bytes.end());
        *out = std::move(frame);
        return true;
    }
#endif
    std::size_t offset = 0;
    if (!take(kHeaderBytes, bytes.size(), &offset, error)) {
        return false;
    }
    uint32_t magic_be = 0;
    uint8_t version = 0;
    uint64_t seq_id_be = 0;
    std::memcpy(&magic_be, bytes.data(), sizeof(magic_be));
    std::memcpy(&version, bytes.data() + sizeof(magic_be), sizeof(version));
    std::memcpy(&seq_id_be, bytes.data() + sizeof(magic_be) + sizeof(version), sizeof(seq_id_be));
    offset = kHeaderBytes;

    if (ntohl(magic_be) != NXR1_MAGIC) {
        if (error != nullptr) *error = "invalid NXR1 magic";
        return false;
    }
    if (version != NXR1_VERSION) {
        if (error != nullptr) *error = "unsupported NXR1 version";
        return false;
    }

    GeospatialFrame frame;
    frame.seq_id = be64_to_host(seq_id_be);
    double* const vector_fields[] = {
        &frame.latitude, &frame.longitude, &frame.altitude,
        &frame.velocity_x, &frame.velocity_y, &frame.velocity_z,
    };
    for (double* field : vector_fields) {
        if (!read_double(bytes, &offset, field, error)) return false;
    }
    if (!read_float(bytes, &offset, &frame.fluidity, error) ||
        !read_float(bytes, &offset, &frame.drag, error) ||
        !read_double(bytes, &offset, &frame.divergence, error)) return false;

    if (!take(kPayloadLenBytes, bytes.size(), &offset, error)) {
        return false;
    }
    uint32_t payload_len_be = 0;
    std::memcpy(&payload_len_be, bytes.data() + offset, sizeof(payload_len_be));
    offset += sizeof(payload_len_be);
    const std::size_t payload_len = ntohl(payload_len_be);

    if (payload_len > max_payload_bytes) {
        if (error != nullptr) {
            *error = "geospatial frame payload exceeds configured limit";
        }
        return false;
    }
    if (!take(payload_len, bytes.size(), &offset, error)) {
        return false;
    }
    frame.payload.assign(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                         bytes.begin() + static_cast<std::ptrdiff_t>(offset + payload_len));
    offset += payload_len;

    if (offset != bytes.size()) {
        if (error != nullptr) {
            *error = "geospatial frame contains trailing bytes";
        }
        return false;
    }

    *out = std::move(frame);
    return true;
}

} // namespace nvlink::geospatial
