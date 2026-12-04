// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#include "numa_payload_arena.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<uint8_t> payload_of(std::size_t size) {
    std::vector<uint8_t> payload(size);
    for (std::size_t i = 0; i < size; ++i) {
        payload[i] = static_cast<uint8_t>((i * 29U + 7U) & 0xffU);
    }
    return payload;
}

#if defined(_WIN32)
std::vector<uint32_t> windows_memory_nodes() {
    ULONG highest = 0;
    require(::GetNumaHighestNodeNumber(&highest) != 0,
            "GetNumaHighestNodeNumber failed");
    std::vector<uint32_t> nodes;
    for (ULONG node = 0; node <= std::min<ULONG>(highest, 63U); ++node) {
        ULONGLONG available = 0;
        if (::GetNumaAvailableMemoryNodeEx(static_cast<USHORT>(node), &available) != 0 &&
            available != 0) {
            nodes.push_back(static_cast<uint32_t>(node));
        }
    }
    require(!nodes.empty(), "Windows reported no memory-bearing NUMA nodes");
    return nodes;
}
#endif

void verify_copy(const nvlink::broker::NumaPayloadArena::Lease& lease,
                 const std::vector<uint8_t>& expected) {
    std::vector<uint8_t> actual(expected.size());
    require(lease.copy_to(0, actual.data(), actual.size()),
            "platform lease could not read the complete payload");
    require(actual == expected, "platform lease payload differs from source");
}

} // namespace

int main() {
    using namespace nvlink::broker;

    try {
        const std::vector<uint8_t> payload = payload_of(256U * 1024U);
        NumaPayloadArena arena(4U * 1024U * 1024U, 16U * 1024U * 1024U);

#if defined(_WIN32)
        const std::vector<uint32_t> nodes = windows_memory_nodes();
        const uint32_t first_node = nodes.front();
        const PlacementIntent bind{
            PlacementMode::Bind, first_node, static_cast<uint64_t>(payload.size())};
        auto bound = arena.allocate(payload.data(), payload.size(), bind);
        require(bound.result.outcome == PlacementOutcome::Honored,
                "Windows VirtualAllocExNuma + QueryWorkingSetEx did not verify the first memory-bearing node");
        require(bound.result.applied_numa_node == first_node,
                "Windows bind result did not identify the requested receiver-local node");
        require(!bound.result.reason.has_value(),
                "Windows honored bind unexpectedly returned a failure reason");
        require(bound.lease != nullptr && bound.lease->data() != nullptr,
                "Windows bind did not return a contiguous node-local lease");
        verify_copy(*bound.lease, payload);

        const uint8_t* released_address = bound.lease->data();
        bound.lease.reset();
        auto reused = arena.allocate(payload.data(), payload.size(), bind);
        require(reused.result.outcome == PlacementOutcome::Honored &&
                reused.lease != nullptr,
                "Windows node-local arena slot was not reusable");
        require(reused.lease->data() == released_address,
                "Windows node-local arena did not recycle its released slot");

        const PlacementIntent interleave{
            PlacementMode::Interleave, std::nullopt,
            static_cast<uint64_t>(payload.size())};
        auto striped = arena.allocate(payload.data(), payload.size(), interleave);
        if (nodes.size() >= 2) {
            require(striped.result.outcome == PlacementOutcome::Honored,
                    "Windows multi-node interleave failed despite multiple memory-bearing nodes");
            require(striped.result.applied_numa_node == std::nullopt,
                    "Windows interleave must not report one applied node");
            require(!striped.result.reason.has_value(),
                    "Windows honored interleave unexpectedly returned a failure reason");
            require(striped.lease != nullptr && striped.lease->data() == nullptr,
                    "Windows multi-node interleave must use a segmented lease");
            verify_copy(*striped.lease, payload);
        } else {
            require(striped.result.outcome == PlacementOutcome::Rejected &&
                    striped.result.reason == PlacementReason::NodeUnavailable,
                    "Windows single-node host did not reject mandatory interleave");
        }
        std::cout << "Windows NUMA allocator and page-node verifier passed\n";
#elif defined(__APPLE__)
        const PlacementIntent prefer{
            PlacementMode::Prefer, 0U, static_cast<uint64_t>(payload.size())};
        auto resident = arena.allocate(payload.data(), payload.size(), prefer);
        require(resident.result.outcome == PlacementOutcome::Fallback,
                "macOS must not claim NUMA placement without a public node verifier");
        require(resident.result.reason == PlacementReason::NodeUnavailable,
                "macOS fallback must identify the unavailable NUMA node domain");
        require(resident.lease != nullptr && resident.lease->data() != nullptr,
                "macOS mincore residency backend did not return its verified fallback arena");
        verify_copy(*resident.lease, payload);

        const PlacementIntent bind{
            PlacementMode::Bind, 0U, static_cast<uint64_t>(payload.size())};
        const auto mandatory = arena.allocate(payload.data(), payload.size(), bind);
        require(mandatory.result.outcome == PlacementOutcome::Rejected &&
                mandatory.result.reason == PlacementReason::NodeUnavailable,
                "macOS mandatory bind must fail closed without a node selection/query API");

        const PlacementIntent interleave{
            PlacementMode::Interleave, std::nullopt,
            static_cast<uint64_t>(payload.size())};
        const auto distributed = arena.allocate(payload.data(), payload.size(), interleave);
        require(distributed.result.outcome == PlacementOutcome::Rejected &&
                distributed.result.reason == PlacementReason::NodeUnavailable,
                "macOS mandatory interleave must fail closed without a node selection/query API");
        std::cout << "macOS resident-page fallback verifier passed (NUMA locality unsupported)\n";
#else
        (void)arena;
        (void)payload;
        throw std::runtime_error("this platform test is only built on Windows and macOS");
#endif
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "numa_payload_arena_platform_test failed: "
                  << error.what() << '\n';
        return 1;
    }
}
