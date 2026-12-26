// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors
#include "rtp_transport.h"
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
#include "overhauled_core.h"
#include <array>
#endif

#include <algorithm>
#include <limits>
#include <utility>

namespace nvlink::media::rtp {
namespace {

void append_u16(std::vector<std::uint8_t>* out, std::uint16_t value) {
    out->push_back(static_cast<std::uint8_t>(value >> 8));
    out->push_back(static_cast<std::uint8_t>(value));
}

void append_u32(std::vector<std::uint8_t>* out, std::uint32_t value) {
    out->push_back(static_cast<std::uint8_t>(value >> 24));
    out->push_back(static_cast<std::uint8_t>(value >> 16));
    out->push_back(static_cast<std::uint8_t>(value >> 8));
    out->push_back(static_cast<std::uint8_t>(value));
}

void append_u64(std::vector<std::uint8_t>* out, std::uint64_t value) {
    append_u32(out, static_cast<std::uint32_t>(value >> 32));
    append_u32(out, static_cast<std::uint32_t>(value));
}

bool read_u16(const std::vector<std::uint8_t>& bytes, std::size_t offset,
              std::uint16_t* value) {
    if (value == nullptr || offset > bytes.size() || bytes.size() - offset < 2) return false;
    *value = static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[offset]) << 8)
                                        | bytes[offset + 1]);
    return true;
}

bool read_u32(const std::vector<std::uint8_t>& bytes, std::size_t offset,
              std::uint32_t* value) {
    if (value == nullptr || offset > bytes.size() || bytes.size() - offset < 4) return false;
    *value = (static_cast<std::uint32_t>(bytes[offset]) << 24)
           | (static_cast<std::uint32_t>(bytes[offset + 1]) << 16)
           | (static_cast<std::uint32_t>(bytes[offset + 2]) << 8)
           | static_cast<std::uint32_t>(bytes[offset + 3]);
    return true;
}

bool fail(std::string* error, const char* message) {
    if (error != nullptr) *error = message;
    return false;
}

} // namespace

bool encode_packet(const Packet& packet, std::vector<std::uint8_t>* out,
                   std::string* error, std::size_t max_datagram_bytes) {
    if (out == nullptr) return fail(error, "RTP output pointer is null");
    if (packet.payload_type > 127 || packet.csrc.size() > 15) {
        return fail(error, "invalid RTP payload type or CSRC count");
    }
    if (packet.extension && packet.extension->data.size() % 4 != 0) {
        return fail(error, "RTP extension data is not word-aligned");
    }
    if (packet.extension && packet.extension->data.size() / 4
                                > std::numeric_limits<std::uint16_t>::max()) {
        return fail(error, "RTP extension is too large");
    }

    const std::size_t extension_bytes = packet.extension
        ? 4 + packet.extension->data.size() : 0;
    if (packet.csrc.size() > (std::numeric_limits<std::size_t>::max() - kRtpHeaderBytes) / 4) {
        return fail(error, "RTP CSRC size overflow");
    }
    std::size_t total = kRtpHeaderBytes + packet.csrc.size() * 4;
    if (extension_bytes > std::numeric_limits<std::size_t>::max() - total) {
        return fail(error, "RTP extension size overflow");
    }
    total += extension_bytes;
    if (packet.payload.size() > std::numeric_limits<std::size_t>::max() - total) {
        return fail(error, "RTP payload size overflow");
    }
    total += packet.payload.size();
    const std::size_t padding_bytes = packet.padding_bytes;
    if (padding_bytes > std::numeric_limits<std::size_t>::max() - total) {
        return fail(error, "RTP padding size overflow");
    }
    total += padding_bytes;
    if (total > max_datagram_bytes || total > 65535) {
        return fail(error, "RTP packet exceeds configured datagram limit");
    }

    std::vector<std::uint8_t> encoded;
    encoded.reserve(total);
    const auto padding = packet.padding_bytes != 0;
    encoded.push_back(static_cast<std::uint8_t>((kRtpVersion << 6)
        | (static_cast<std::uint8_t>(padding) << 5)
        | (static_cast<std::uint8_t>(packet.extension.has_value()) << 4)
        | static_cast<std::uint8_t>(packet.csrc.size())));
    encoded.push_back(static_cast<std::uint8_t>((static_cast<std::uint8_t>(packet.marker) << 7)
                                                | packet.payload_type));
    append_u16(&encoded, packet.sequence_number);
    append_u32(&encoded, packet.timestamp);
    append_u32(&encoded, packet.ssrc);
    for (const auto csrc : packet.csrc) append_u32(&encoded, csrc);
    if (packet.extension) {
        append_u16(&encoded, packet.extension->profile);
        append_u16(&encoded, static_cast<std::uint16_t>(packet.extension->data.size() / 4));
        encoded.insert(encoded.end(), packet.extension->data.begin(), packet.extension->data.end());
    }
    encoded.insert(encoded.end(), packet.payload.begin(), packet.payload.end());
    if (padding) {
        encoded.resize(total, 0);
        encoded.back() = packet.padding_bytes;
    }
    *out = std::move(encoded);
    return true;
}

bool decode_packet(const std::vector<std::uint8_t>& bytes, Packet* out,
                   std::string* error, std::size_t max_datagram_bytes) {
    if (out == nullptr) return fail(error, "RTP output packet pointer is null");
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    {
        OhCoreRtpView view{};
        const auto status = overhauled_core_rtp_decode_v1(bytes.data(), bytes.size(), max_datagram_bytes, &view);
        if (status != 0) {
            switch (status) {
                case 9: return fail(error, "RTP packet length is invalid");
                case 10: return fail(error, "unsupported RTP version");
                case 11: return fail(error, "RTP CSRC list is truncated");
                case 12: return fail(error, "RTP extension header is truncated");
                case 13: return fail(error, "RTP extension data is truncated");
                case 14: return fail(error, "RTP padding length is invalid");
                default: return fail(error, "RTP fixed header is truncated");
            }
        }
        Packet packet;
        packet.sequence_number = view.sequence;
        packet.timestamp = view.timestamp; packet.ssrc = view.ssrc;
        packet.marker = view.marker != 0; packet.payload_type = view.payload_type;
        packet.padding_bytes = view.padding;
        packet.csrc.assign(view.csrc, view.csrc + view.csrc_count);
        if (view.has_extension) {
            HeaderExtension extension;
            extension.profile = view.extension_profile;
            if (view.extension.len)
                extension.data.assign(view.extension.data, view.extension.data + view.extension.len);
            packet.extension = std::move(extension);
        }
        if (view.payload.len)
            packet.payload.assign(view.payload.data, view.payload.data + view.payload.len);
        *out = std::move(packet);
        return true;
    }
#endif
    if (bytes.size() < kRtpHeaderBytes || bytes.size() > max_datagram_bytes) {
        return fail(error, "RTP packet length is invalid");
    }
    if ((bytes[0] >> 6) != kRtpVersion) return fail(error, "unsupported RTP version");
    const bool has_padding = (bytes[0] & 0x20) != 0;
    const bool has_extension = (bytes[0] & 0x10) != 0;
    const auto csrc_count = static_cast<std::size_t>(bytes[0] & 0x0f);
    Packet packet;
    packet.marker = (bytes[1] & 0x80) != 0;
    packet.payload_type = static_cast<std::uint8_t>(bytes[1] & 0x7f);
    if (!read_u16(bytes, 2, &packet.sequence_number)
        || !read_u32(bytes, 4, &packet.timestamp)
        || !read_u32(bytes, 8, &packet.ssrc)) {
        return fail(error, "RTP fixed header is truncated");
    }

    std::size_t offset = kRtpHeaderBytes;
    const std::size_t csrc_bytes = csrc_count * 4;
    if (csrc_bytes > bytes.size() - offset) return fail(error, "RTP CSRC list is truncated");
    packet.csrc.reserve(csrc_count);
    for (std::size_t i = 0; i < csrc_count; ++i) {
        std::uint32_t value = 0;
        if (!read_u32(bytes, offset, &value)) return fail(error, "RTP CSRC entry is truncated");
        packet.csrc.push_back(value);
        offset += 4;
    }

    if (has_extension) {
        std::uint16_t profile = 0;
        std::uint16_t words = 0;
        if (!read_u16(bytes, offset, &profile) || !read_u16(bytes, offset + 2, &words)) {
            return fail(error, "RTP extension header is truncated");
        }
        offset += 4;
        const std::size_t extension_bytes = static_cast<std::size_t>(words) * 4;
        if (extension_bytes > bytes.size() - offset) {
            return fail(error, "RTP extension data is truncated");
        }
        HeaderExtension extension;
        extension.profile = profile;
        extension.data.assign(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                              bytes.begin() + static_cast<std::ptrdiff_t>(offset + extension_bytes));
        packet.extension = std::move(extension);
        offset += extension_bytes;
    }

    std::size_t end = bytes.size();
    if (has_padding) {
        const auto padding = bytes.back();
        if (padding == 0 || padding > end - offset) {
            return fail(error, "RTP padding length is invalid");
        }
        packet.padding_bytes = padding;
        end -= padding;
    }
    if (end < offset) return fail(error, "RTP payload range is invalid");
    packet.payload.assign(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                          bytes.begin() + static_cast<std::ptrdiff_t>(end));
    *out = std::move(packet);
    return true;
}

bool encode_ykrf_fragment(const YkrfFragment& fragment,
                          std::vector<std::uint8_t>* out,
                          std::string* error) {
    if (out == nullptr) return fail(error, "YKRF output pointer is null");
    if (fragment.frame_length == 0 || fragment.payload.empty()
        || fragment.frame_offset > fragment.frame_length
        || fragment.payload.size() > fragment.frame_length - fragment.frame_offset) {
        return fail(error, "invalid YKRF fragment range");
    }
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    {
        std::array<uint8_t, kYkrfHeaderBytes> header{};
        if (overhauled_core_ykrf_header_v1(fragment.frame_offset, fragment.frame_length,
                fragment.payload.size(), header.data()) != 0)
            return fail(error, "invalid YKRF fragment range");
        std::vector<uint8_t> wire;
        wire.reserve(header.size() + fragment.payload.size());
        wire.insert(wire.end(), header.begin(), header.end());
        wire.insert(wire.end(), fragment.payload.begin(), fragment.payload.end());
        *out = std::move(wire);
        return true;
    }
#endif
    std::vector<std::uint8_t> encoded;
    encoded.reserve(kYkrfHeaderBytes + fragment.payload.size());
    encoded.insert(encoded.end(), {'Y', 'K', 'R', 'F', 1, 0, 0, 0});
    append_u32(&encoded, fragment.frame_offset);
    append_u32(&encoded, fragment.frame_length);
    encoded.insert(encoded.end(), fragment.payload.begin(), fragment.payload.end());
    *out = std::move(encoded);
    return true;
}

bool decode_ykrf_fragment(const std::vector<std::uint8_t>& bytes,
                          YkrfFragment* out,
                          std::string* error) {
    if (out == nullptr) return fail(error, "YKRF output fragment pointer is null");
#ifdef OVERHAULED_RUST_PORTABLE_RUNTIME
    {
        OhCoreYkrfView view{};
        const auto status = overhauled_core_ykrf_decode_v1(bytes.data(), bytes.size(), &view);
        if (status != 0)
            return fail(error, status == 15 ? "invalid YKRF header" : "YKRF fragment range is invalid");
        YkrfFragment fragment;
        fragment.frame_offset = view.offset; fragment.frame_length = view.length;
        fragment.payload.assign(view.payload.data, view.payload.data + view.payload.len);
        *out = std::move(fragment);
        return true;
    }
#endif
    if (bytes.size() <= kYkrfHeaderBytes
        || bytes[0] != 'Y' || bytes[1] != 'K' || bytes[2] != 'R' || bytes[3] != 'F'
        || bytes[4] != 1 || bytes[5] != 0 || bytes[6] != 0 || bytes[7] != 0) {
        return fail(error, "invalid YKRF header");
    }
    YkrfFragment fragment;
    if (!read_u32(bytes, 8, &fragment.frame_offset)
        || !read_u32(bytes, 12, &fragment.frame_length)) {
        return fail(error, "YKRF fragment header is truncated");
    }
    fragment.payload.assign(bytes.begin() + static_cast<std::ptrdiff_t>(kYkrfHeaderBytes),
                            bytes.end());
    if (fragment.frame_length == 0 || fragment.frame_offset > fragment.frame_length
        || fragment.payload.size() > fragment.frame_length - fragment.frame_offset) {
        return fail(error, "YKRF fragment range is invalid");
    }
    *out = std::move(fragment);
    return true;
}

YkrfReassembler::YkrfReassembler(std::size_t max_frame_bytes) noexcept
    : max_frame_bytes_(max_frame_bytes) {}

bool YkrfReassembler::valid() const noexcept {
    return max_frame_bytes_ != 0 && max_frame_bytes_ <= kDefaultMaxReassemblyFrameBytes;
}

void YkrfReassembler::reset() noexcept {
    active_ = false;
    ssrc_ = 0;
    timestamp_ = 0;
    frame_length_ = 0;
    received_bytes_ = 0;
    marker_seen_ = false;
    frame_.clear();
    covered_.clear();
    fragments_.clear();
}

bool YkrfReassembler::push_packet(const Packet& packet,
                                  std::vector<std::uint8_t>* completed,
                                  bool* frame_complete,
                                  std::string* error) {
    if (completed == nullptr || frame_complete == nullptr) {
        return fail(error, "YKRF reassembly output pointer is null");
    }
    *frame_complete = false;
    if (!valid()) return fail(error, "YKRF reassembly limit is invalid");

    YkrfFragment fragment;
    if (!decode_ykrf_fragment(packet.payload, &fragment, error)) return false;
    const std::size_t frame_length = fragment.frame_length;
    const std::size_t offset = fragment.frame_offset;
    if (frame_length > max_frame_bytes_) return fail(error, "YKRF frame exceeds reassembly limit");
    if (offset > frame_length || fragment.payload.size() > frame_length - offset) {
        return fail(error, "YKRF fragment range exceeds frame");
    }
    const std::size_t end = offset + fragment.payload.size();
    if (packet.marker != (end == frame_length)) {
        return fail(error, "RTP marker does not match final YKRF fragment");
    }

    if (!active_) {
        active_ = true;
        ssrc_ = packet.ssrc;
        timestamp_ = packet.timestamp;
        frame_length_ = frame_length;
        received_bytes_ = 0;
        marker_seen_ = false;
        frame_.assign(frame_length_, 0);
        covered_.assign(frame_length_, 0);
        fragments_.clear();
        fragments_.reserve(kMaxReassemblyFragments);
    }
    if (ssrc_ != packet.ssrc || timestamp_ != packet.timestamp || frame_length_ != frame_length) {
        return fail(error, "RTP fragments do not belong to the same frame");
    }

    for (const auto& previous : fragments_) {
        if (previous.sequence_number == packet.sequence_number) {
            const bool same_range = previous.offset == offset
                && previous.length == fragment.payload.size();
            const bool same_bytes = same_range
                && std::equal(fragment.payload.begin(), fragment.payload.end(),
                              frame_.begin() + static_cast<std::ptrdiff_t>(offset));
            if (same_bytes) return true;
            return fail(error, "RTP sequence number was reused for different fragment data");
        }
    }
    if (fragments_.size() >= kMaxReassemblyFragments) {
        return fail(error, "YKRF frame contains too many fragments");
    }
    for (std::size_t i = offset; i < end; ++i) {
        if (covered_[i] != 0) return fail(error, "YKRF fragments overlap");
    }

    std::copy(fragment.payload.begin(), fragment.payload.end(),
              frame_.begin() + static_cast<std::ptrdiff_t>(offset));
    std::fill(covered_.begin() + static_cast<std::ptrdiff_t>(offset),
              covered_.begin() + static_cast<std::ptrdiff_t>(end), 1);
    received_bytes_ += fragment.payload.size();
    fragments_.push_back({packet.sequence_number, offset, fragment.payload.size()});
    marker_seen_ = marker_seen_ || packet.marker;

    if (received_bytes_ == frame_length_ && marker_seen_) {
        *completed = std::move(frame_);
        *frame_complete = true;
        reset();
    }
    return true;
}

bool encode_sender_report(const SenderReport& report,
                          std::vector<std::uint8_t>* out,
                          std::string* error,
                          std::size_t max_compound_bytes) {
    if (out == nullptr) return fail(error, "RTCP output pointer is null");
    if (report.cname.empty() || report.cname.size() > 255) {
        return fail(error, "RTCP CNAME must contain 1..=255 bytes");
    }
    std::vector<std::uint8_t> encoded;
    encoded.reserve(28 + 16 + report.cname.size());
    encoded.insert(encoded.end(), {0x80, kRtcpSenderReportType, 0, 6});
    append_u32(&encoded, report.ssrc);
    append_u64(&encoded, report.ntp_timestamp);
    append_u32(&encoded, report.rtp_timestamp);
    append_u32(&encoded, report.packet_count);
    append_u32(&encoded, report.octet_count);

    std::vector<std::uint8_t> sdes;
    sdes.insert(sdes.end(), {0x81, kRtcpSdesType, 0, 0});
    append_u32(&sdes, report.ssrc);
    sdes.push_back(1); // CNAME item
    sdes.push_back(static_cast<std::uint8_t>(report.cname.size()));
    sdes.insert(sdes.end(), report.cname.begin(), report.cname.end());
    sdes.push_back(0); // END
    while (sdes.size() % 4 != 0) sdes.push_back(0);
    const auto words_minus_one = static_cast<std::uint16_t>(sdes.size() / 4 - 1);
    sdes[2] = static_cast<std::uint8_t>(words_minus_one >> 8);
    sdes[3] = static_cast<std::uint8_t>(words_minus_one);
    encoded.insert(encoded.end(), sdes.begin(), sdes.end());
    if (encoded.size() > max_compound_bytes) {
        return fail(error, "RTCP compound packet exceeds configured limit");
    }
    *out = std::move(encoded);
    return true;
}

bool decode_receiver_report(const std::vector<std::uint8_t>& bytes,
                            ReceiverReport* out,
                            std::string* error) {
    if (out == nullptr) return fail(error, "RTCP receiver-report output pointer is null");
    if (bytes.size() < 8 || (bytes[0] >> 6) != 2 || bytes[1] != kRtcpReceiverReportType) {
        return fail(error, "invalid RTCP receiver-report header");
    }
    const std::size_t count = bytes[0] & 0x1f;
    const std::size_t expected = 8 + count * 24;
    const std::size_t declared = (static_cast<std::size_t>(
        (static_cast<std::uint16_t>(bytes[2]) << 8) | bytes[3]) + 1) * 4;
    if (declared != expected || bytes.size() != expected) {
        return fail(error, "invalid RTCP receiver-report length");
    }
    ReceiverReport report;
    if (!read_u32(bytes, 4, &report.ssrc)) return fail(error, "RTCP receiver SSRC is truncated");
    report.reports.reserve(count);
    std::size_t offset = 8;
    for (std::size_t i = 0; i < count; ++i) {
        ReceiverReportBlock block;
        if (!read_u32(bytes, offset, &block.source_ssrc)) return fail(error, "RTCP report SSRC is truncated");
        block.fraction_lost = bytes[offset + 4];
        std::int32_t lost = (static_cast<std::int32_t>(bytes[offset + 5]) << 16)
                          | (static_cast<std::int32_t>(bytes[offset + 6]) << 8)
                          | static_cast<std::int32_t>(bytes[offset + 7]);
        if ((lost & 0x00800000) != 0) lost |= static_cast<std::int32_t>(0xff000000);
        block.cumulative_lost = lost;
        if (!read_u32(bytes, offset + 8, &block.extended_highest_sequence)
            || !read_u32(bytes, offset + 12, &block.jitter)
            || !read_u32(bytes, offset + 16, &block.last_sender_report)
            || !read_u32(bytes, offset + 20, &block.delay_since_last_sender_report)) {
            return fail(error, "RTCP report block is truncated");
        }
        report.reports.push_back(block);
        offset += 24;
    }
    *out = std::move(report);
    return true;
}

} // namespace nvlink::media::rtp
