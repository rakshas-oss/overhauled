// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors
#include "rtp_transport.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

int main() {
    using namespace nvlink::media::rtp;

    // Shared Rust/C++ wire vector for an RTP v2 packet (dynamic PT 96).
    Packet basic;
    basic.marker = true;
    basic.payload_type = 96;
    basic.sequence_number = 0x1234;
    basic.timestamp = 0x01020304;
    basic.ssrc = 0xaabbccdd;
    basic.payload = {0x11, 0x22, 0x33};
    const std::vector<std::uint8_t> expected{
        0x80,0xe0,0x12,0x34,0x01,0x02,0x03,0x04,
        0xaa,0xbb,0xcc,0xdd,0x11,0x22,0x33
    };
    std::vector<std::uint8_t> encoded;
    std::string error;
    assert(encode_packet(basic, &encoded, &error));
    assert(encoded == expected);
    Packet decoded;
    assert(decode_packet(expected, &decoded, &error));
    assert(decoded.marker && decoded.payload_type == 96);
    assert(decoded.sequence_number == 0x1234);
    assert(decoded.timestamp == 0x01020304);
    assert(decoded.ssrc == 0xaabbccdd);
    assert(decoded.payload == basic.payload);

    {
        Packet extended;
        extended.payload_type = 100;
        extended.sequence_number = 7;
        extended.timestamp = 9;
        extended.ssrc = 11;
        extended.csrc = {1, 2};
        extended.extension = HeaderExtension{0xbede, {1, 2, 3, 4}};
        extended.padding_bytes = 4;
        extended.payload = {5, 6, 7};
        assert(encode_packet(extended, &encoded, &error));
        assert(decode_packet(encoded, &decoded, &error));
        assert(decoded.csrc == extended.csrc);
        assert(decoded.extension.has_value());
        assert(decoded.extension->profile == extended.extension->profile);
        assert(decoded.extension->data == extended.extension->data);
        assert(decoded.padding_bytes == 4);
        assert(decoded.payload == extended.payload);
    }
    {
        auto malformed = expected;
        malformed[0] = 0x40; // RTP version 1
        assert(!decode_packet(malformed, &decoded, &error));
        malformed = expected;
        malformed[0] = 0xa0; // padding bit with a zero padding count
        assert(!decode_packet(malformed, &decoded, &error));
        assert(!decode_packet(std::vector<std::uint8_t>(expected.begin(), expected.begin() + 11),
                              &decoded, &error));
    }

    {
        YkrfFragment fragment;
        fragment.frame_offset = 1200;
        fragment.frame_length = 2400;
        fragment.payload = {9, 8, 7, 6};
        std::vector<std::uint8_t> fragment_bytes;
        assert(encode_ykrf_fragment(fragment, &fragment_bytes, &error));
        assert(fragment_bytes[0] == 'Y' && fragment_bytes[3] == 'F');
        YkrfFragment roundtrip;
        assert(decode_ykrf_fragment(fragment_bytes, &roundtrip, &error));
        assert(roundtrip.frame_offset == fragment.frame_offset);
        assert(roundtrip.frame_length == fragment.frame_length);
        assert(roundtrip.payload == fragment.payload);

        // Same YKRF/1 fragment vector is pinned in YuKKi-OS tests.
        YkrfFragment shared;
        shared.frame_offset = 8;
        shared.frame_length = 11;
        shared.payload = {1, 2, 3};
        const std::vector<std::uint8_t> shared_expected{
            0x59, 0x4b, 0x52, 0x46, 0x01, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x0b,
            0x01, 0x02, 0x03
        };
        assert(encode_ykrf_fragment(shared, &fragment_bytes, &error));
        assert(fragment_bytes == shared_expected);
        YkrfFragment shared_roundtrip;
        assert(decode_ykrf_fragment(shared_expected, &shared_roundtrip, &error));
        assert(shared_roundtrip.frame_offset == 8 && shared_roundtrip.frame_length == 11);
        assert(shared_roundtrip.payload == std::vector<std::uint8_t>({1, 2, 3}));

        fragment.frame_offset = fragment.frame_length;
        assert(!encode_ykrf_fragment(fragment, &fragment_bytes, &error));
    }

    {
        auto make_fragment_packet = [](std::uint16_t sequence, std::uint32_t timestamp,
                                       std::uint32_t offset, std::vector<std::uint8_t> payload,
                                       bool marker) {
            Packet packet;
            packet.marker = marker;
            packet.payload_type = 96;
            packet.sequence_number = sequence;
            packet.timestamp = timestamp;
            packet.ssrc = 77;
            YkrfFragment fragment;
            fragment.frame_offset = offset;
            fragment.frame_length = 6;
            fragment.payload = std::move(payload);
            std::string fragment_error;
            assert(encode_ykrf_fragment(fragment, &packet.payload, &fragment_error));
            return packet;
        };

        YkrfReassembler reassembler(64);
        assert(reassembler.valid());
        std::vector<std::uint8_t> completed;
        bool is_complete = false;
        const auto first = make_fragment_packet(10, 900, 0, {1, 2}, false);
        const auto middle = make_fragment_packet(11, 900, 2, {3, 4}, false);
        const auto last = make_fragment_packet(12, 900, 4, {5, 6}, true);
        assert(reassembler.push_packet(last, &completed, &is_complete, &error));
        assert(!is_complete);
        assert(reassembler.push_packet(last, &completed, &is_complete, &error));
        assert(!is_complete); // exact retransmission is idempotent
        assert(reassembler.push_packet(middle, &completed, &is_complete, &error));
        assert(!is_complete);
        assert(reassembler.push_packet(first, &completed, &is_complete, &error));
        assert(is_complete);
        assert((completed == std::vector<std::uint8_t>{1, 2, 3, 4, 5, 6}));

        YkrfReassembler overlap_reassembler(64);
        const auto base = make_fragment_packet(20, 901, 0, {1, 2, 3, 4}, false);
        const auto overlap = make_fragment_packet(21, 901, 2, {3, 4, 5, 6}, true);
        assert(overlap_reassembler.push_packet(base, &completed, &is_complete, &error));
        assert(!overlap_reassembler.push_packet(overlap, &completed, &is_complete, &error));
        assert(error == "YKRF fragments overlap");

        YkrfReassembler invalid_limit(0);
        assert(!invalid_limit.valid());
        assert(!invalid_limit.push_packet(first, &completed, &is_complete, &error));
    }

    {
        SenderReport report;
        report.ssrc = 7;
        report.ntp_timestamp = 0x123456789abcdef0ULL;
        report.rtp_timestamp = 9;
        report.packet_count = 10;
        report.octet_count = 11;
        report.cname = "node-a";
        std::vector<std::uint8_t> compound;
        assert(encode_sender_report(report, &compound, &error));
        const std::vector<std::uint8_t> expected_compound{
            0x80, 200, 0, 6, 0, 0, 0, 7,
            0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0,
            0, 0, 0, 9, 0, 0, 0, 10, 0, 0, 0, 11,
            0x81, 202, 0, 4, 0, 0, 0, 7, 1, 6,
            'n', 'o', 'd', 'e', '-', 'a', 0, 0, 0, 0
        };
        if (compound != expected_compound) {
            std::cerr << "RTCP actual (" << compound.size() << "):";
            for (const auto byte : compound) {
                std::cerr << " " << std::hex << static_cast<unsigned>(byte);
            }
            std::cerr << std::dec << "\\nRTCP expected (" << expected_compound.size() << "):";
            for (const auto byte : expected_compound) {
                std::cerr << " " << std::hex << static_cast<unsigned>(byte);
            }
            std::cerr << std::dec << '\\n';
        }
        assert(compound == expected_compound);
        assert(!encode_sender_report(SenderReport{}, &compound, &error));
    }

    {
        // RR with one report block, including a negative signed 24-bit loss count.
        std::vector<std::uint8_t> rr{
            0x81, kRtcpReceiverReportType, 0, 7,
            0, 0, 0, 7,       // reporter SSRC
            0, 0, 0, 8,       // source SSRC
            5, 0xff, 0xff, 0xfe, // fraction lost, cumulative lost = -2
            0, 0, 1, 0,       // extended highest sequence
            0, 0, 0, 12,      // jitter
            0, 0, 0, 13,      // LSR
            0, 0, 0, 14       // DLSR
        };
        ReceiverReport report;
        assert(decode_receiver_report(rr, &report, &error));
        assert(report.ssrc == 7 && report.reports.size() == 1);
        assert(report.reports[0].source_ssrc == 8);
        assert(report.reports[0].cumulative_lost == -2);
        assert(report.reports[0].jitter == 12);
        rr[3] = 6; // declared packet length no longer matches one report block
        assert(!decode_receiver_report(rr, &report, &error));
    }

    std::cout << "rtp_transport_test passed\n";
    return 0;
}
