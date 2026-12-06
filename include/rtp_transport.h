// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace nvlink::media::rtp {

constexpr std::uint8_t kRtpVersion = 2;
constexpr std::size_t kRtpHeaderBytes = 12;
constexpr std::size_t kDefaultMaxDatagramBytes = 1200;
constexpr std::uint8_t kRtcpSenderReportType = 200;
constexpr std::uint8_t kRtcpReceiverReportType = 201;
constexpr std::uint8_t kRtcpSdesType = 202;
constexpr std::size_t kYkrfHeaderBytes = 16;

struct HeaderExtension {
    std::uint16_t profile = 0;
    std::vector<std::uint8_t> data; // Must be word-aligned.
};

struct Packet {
    bool marker = false;
    std::uint8_t payload_type = 96;
    std::uint16_t sequence_number = 0;
    std::uint32_t timestamp = 0;
    std::uint32_t ssrc = 0;
    std::vector<std::uint32_t> csrc;
    std::optional<HeaderExtension> extension;
    std::uint8_t padding_bytes = 0;
    std::vector<std::uint8_t> payload;
};

bool encode_packet(const Packet& packet, std::vector<std::uint8_t>* out,
                   std::string* error,
                   std::size_t max_datagram_bytes = kDefaultMaxDatagramBytes);
bool decode_packet(const std::vector<std::uint8_t>& bytes, Packet* out,
                   std::string* error,
                   std::size_t max_datagram_bytes = kDefaultMaxDatagramBytes);

struct YkrfFragment {
    std::uint32_t frame_offset = 0;
    std::uint32_t frame_length = 0;
    std::vector<std::uint8_t> payload;
};

bool encode_ykrf_fragment(const YkrfFragment& fragment,
                          std::vector<std::uint8_t>* out,
                          std::string* error);
bool decode_ykrf_fragment(const std::vector<std::uint8_t>& bytes,
                          YkrfFragment* out,
                          std::string* error);

constexpr std::size_t kMaxReassemblyFragments = 512;
constexpr std::size_t kDefaultMaxReassemblyFrameBytes = 256 * 1024 + 1024;

/// Reassembles one bounded YKRF frame at a time. Fragments may arrive out of
/// order. Exact duplicate packets during assembly are ignored; conflicting duplicates,
/// overlapping ranges, mixed timestamps/SSRCs and excess fragments are rejected.
class YkrfReassembler {
public:
    explicit YkrfReassembler(
        std::size_t max_frame_bytes = kDefaultMaxReassemblyFrameBytes) noexcept;

    bool valid() const noexcept;
    void reset() noexcept;
    bool push_packet(const Packet& packet, std::vector<std::uint8_t>* completed,
                     bool* frame_complete, std::string* error);

private:
    struct FragmentRecord {
        std::uint16_t sequence_number = 0;
        std::size_t offset = 0;
        std::size_t length = 0;
    };

    std::size_t max_frame_bytes_ = 0;
    bool active_ = false;
    std::uint32_t ssrc_ = 0;
    std::uint32_t timestamp_ = 0;
    std::size_t frame_length_ = 0;
    std::size_t received_bytes_ = 0;
    bool marker_seen_ = false;
    std::vector<std::uint8_t> frame_;
    std::vector<std::uint8_t> covered_;
    std::vector<FragmentRecord> fragments_;
};

struct SenderReport {
    std::uint32_t ssrc = 0;
    std::uint64_t ntp_timestamp = 0;
    std::uint32_t rtp_timestamp = 0;
    std::uint32_t packet_count = 0;
    std::uint32_t octet_count = 0;
    std::string cname;
};

// Emits a compound RTCP SR + one-chunk SDES CNAME packet.
bool encode_sender_report(const SenderReport& report,
                          std::vector<std::uint8_t>* out,
                          std::string* error,
                          std::size_t max_compound_bytes = 1500);

struct ReceiverReportBlock {
    std::uint32_t source_ssrc = 0;
    std::uint8_t fraction_lost = 0;
    std::int32_t cumulative_lost = 0; // Signed 24-bit RTCP field.
    std::uint32_t extended_highest_sequence = 0;
    std::uint32_t jitter = 0;
    std::uint32_t last_sender_report = 0;
    std::uint32_t delay_since_last_sender_report = 0;
};

struct ReceiverReport {
    std::uint32_t ssrc = 0;
    std::vector<ReceiverReportBlock> reports;
};

bool decode_receiver_report(const std::vector<std::uint8_t>& bytes,
                            ReceiverReport* out,
                            std::string* error);

} // namespace nvlink::media::rtp
