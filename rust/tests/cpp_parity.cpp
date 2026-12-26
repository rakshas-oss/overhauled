// SPDX-License-Identifier: MIT
// Compare the legacy public decoder with the Rust borrowed-view bridge.
#include "broker_protocol.h"
#include "brk2_protocol.h"
#include "rust_request_bridge.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace nvlink::broker;

namespace {
void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<uint8_t> unhex(const std::string& hex) {
    require(hex.size() % 2 == 0, "invalid fixture hex");
    std::vector<uint8_t> result;
    for (std::size_t i = 0; i < hex.size(); i += 2)
        result.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
    return result;
}

void compare(const BrokerRequest& lhs, const BrokerRequest& rhs) {
    require(lhs.task_id == rhs.task_id && lhs.source == rhs.source &&
            lhs.destination == rhs.destination && lhs.kind == rhs.kind &&
            lhs.priority == rhs.priority && lhs.timeout_ms == rhs.timeout_ms &&
            lhs.payload == rhs.payload && lhs.device_preference == rhs.device_preference &&
            lhs.worker_class == rhs.worker_class &&
            lhs.worker_class_explicit == rhs.worker_class_explicit &&
            lhs.spatial_affinity_key == rhs.spatial_affinity_key &&
            lhs.preferred_numa_node == rhs.preferred_numa_node &&
            lhs.deadline_unix_ns == rhs.deadline_unix_ns &&
            lhs.locality_placement.has_value() == rhs.locality_placement.has_value(),
            "decoded request mismatch");
    if (lhs.locality_placement) {
        const auto& a = *lhs.locality_placement;
        const auto& b = *rhs.locality_placement;
        require(a.mode == b.mode && a.numa_node == b.numa_node && a.max_bytes == b.max_bytes,
                "locality placement mismatch");
    }
}

void compare_body(uint8_t version, const std::vector<uint8_t>& bytes, bool expected) {
    ProtocolLimits limits;
    BrokerRequest legacy, rust;
    uint64_t old_id = 0, new_id = 0;
    std::string error;
    const bool a = version == 1 ? decode_request_frame(bytes, &legacy, &error, limits)
                                : decode_brk2_request_body(bytes, &legacy, &old_id, &error, limits);
    const bool b = rust_core::decode(version, bytes, rust, new_id, limits);
    require(a == expected && b == expected, "decoder acceptance mismatch: " + error);
    if (a) {
        require(old_id == new_id, "request ID mismatch");
        compare(legacy, rust);
    }
}

void append_tlv(std::vector<uint8_t>& bytes, uint16_t id, uint8_t kind, uint8_t flags,
                const std::vector<uint8_t>& value) {
    const auto n = static_cast<uint32_t>(value.size());
    bytes.insert(bytes.end(), {static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id),
        kind, flags, static_cast<uint8_t>(n >> 24), static_cast<uint8_t>(n >> 16),
        static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n)});
    bytes.insert(bytes.end(), value.begin(), value.end());
}

void set_len(std::vector<uint8_t>& body) {
    const auto n = static_cast<uint32_t>(body.size() - 32);
    for (int i = 0; i < 4; ++i)
        body[28 + i] = static_cast<uint8_t>(n >> ((3-i)*8));
}
} // namespace

int main() try {
    std::ifstream input(BRK_CONFORMANCE_CORPUS);
    require(static_cast<bool>(input), "missing shared corpus");
    std::string line;
    std::size_t requests = 0;
    std::vector<uint8_t> base;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == ';') continue;
        std::stringstream ss(line);
        std::vector<std::string> row;
        for (std::string part; std::getline(ss, part, '|');) row.push_back(part);
        require(row.size() == 5, "invalid corpus row");
        if (row[2] != "request") continue;
        auto bytes = unhex(row[4]);
        try {
            compare_body(row[1] == "BRK1" ? 1 : 2, bytes, row[3] == "accept");
        } catch (const std::exception& e) {
            throw std::runtime_error(row[0] + ": " + e.what());
        }
        if (row[0] == "brk2-request-valid") base = bytes;
        ++requests;
    }
    require(requests == 14 && !base.empty(), "corpus request count mismatch");

    // Exercise optional placement, affinity, preference and class directives.
    append_tlv(base, 10, 8, 0, {'n','p','u'});
    append_tlv(base, 11, 8, 0, {'r','e','a','l','t','i','m','e','-','s','p','a','t','i','a','l'});
    append_tlv(base, 12, 4, 0, {0,0,0,0,0,0,0,17});
    append_tlv(base, 13, 3, 0, {0,0,0,2});
    std::vector<uint8_t> placement;
    append_tlv(placement, 1, 2, 0, {0,1});
    append_tlv(placement, 2, 1, 0, {1});
    append_tlv(placement, 3, 1, 0, {2});
    append_tlv(placement, 4, 3, 0, {0,0,0,2});
    append_tlv(placement, 5, 4, 0, {0,0,0,0,0,0,0,4});
    append_tlv(base, 14, 11, 1, placement);
    set_len(base);
    compare_body(2, base, true);

    // FFI must never publish an output on invalid input.
    OhCoreRequestView view{};
    view.request_id = 42;
    const uint8_t bad[] = {0};
    require(overhauled_core_decode_request_v1(2, bad, sizeof(bad),
        1024, 512, 1024, &view) != 0 && view.request_id == 42, "FFI failure publication");

    std::cout << "Rust/C++ request parity passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
