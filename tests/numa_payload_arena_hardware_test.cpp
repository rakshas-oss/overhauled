// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#include "numa_payload_arena.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include <linux/mempolicy.h>
#include <sys/syscall.h>
#include <unistd.h>

#if !defined(SYS_get_mempolicy) || !defined(SYS_mbind) || !defined(SYS_move_pages)
#error "NUMA hardware validation requires get_mempolicy, mbind, and move_pages syscalls"
#endif

namespace {

constexpr std::size_t kMaxNumaNodeId = 4096;
constexpr std::size_t kBytesPerNode = 8U * 1024U * 1024U;
constexpr std::size_t kTotalArenaBytes = 32U * 1024U * 1024U;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<uint32_t> allowed_nodes() {
    constexpr std::size_t bits_per_word = sizeof(unsigned long) * 8U;
    constexpr std::size_t words =
        (kMaxNumaNodeId + bits_per_word - 1U) / bits_per_word;
    std::vector<unsigned long> mask(words, 0UL);

    if (::syscall(SYS_get_mempolicy, nullptr, mask.data(),
                  static_cast<unsigned long>(kMaxNumaNodeId), nullptr,
                  MPOL_F_MEMS_ALLOWED) != 0) {
        throw std::runtime_error("get_mempolicy(MPOL_F_MEMS_ALLOWED) failed");
    }

    std::vector<uint32_t> nodes;
    for (std::size_t node = 0; node < kMaxNumaNodeId; ++node) {
        if ((mask[node / bits_per_word] &
             (1UL << (node % bits_per_word))) != 0) {
            nodes.push_back(static_cast<uint32_t>(node));
        }
    }
    require(!nodes.empty(), "the process has no allowed NUMA memory nodes");
    return nodes;
}

std::vector<uint8_t> make_payload(std::size_t size) {
    std::vector<uint8_t> payload(size);
    for (std::size_t i = 0; i < size; ++i) {
        payload[i] = static_cast<uint8_t>((i * 131U + 17U) & 0xffU);
    }
    return payload;
}

} // namespace

int main() {
    using namespace nvlink::broker;

    try {
        const long page_size_value = ::sysconf(_SC_PAGESIZE);
        require(page_size_value > 0, "could not determine system page size");
        const std::size_t page_size = static_cast<std::size_t>(page_size_value);
        const std::vector<uint32_t> nodes = allowed_nodes();

        NumaPayloadArena arena(kBytesPerNode, kTotalArenaBytes);

        const std::vector<uint8_t> bind_payload = make_payload(page_size * 2U + 17U);
        const PlacementIntent bind_intent{
            PlacementMode::Bind, nodes.front(),
            static_cast<uint64_t>(bind_payload.size())
        };

        auto bound = arena.allocate(bind_payload.data(), bind_payload.size(), bind_intent);
        require(bound.result.outcome == PlacementOutcome::Honored,
                "mandatory bind was not allocator-verified");
        require(bound.result.applied_numa_node == nodes.front(),
                "bind result did not identify the requested receiver-local node");
        require(!bound.result.reason.has_value(), "honored bind unexpectedly carried a reason");
        require(bound.lease != nullptr && bound.lease->data() != nullptr,
                "honored bind did not return an arena lease");
        require(std::equal(bind_payload.begin(), bind_payload.end(), bound.lease->data()),
                "bound arena payload differs from the source payload");

        const uint8_t* first_slot = bound.lease->data();
        bound.lease.reset();
        auto reused = arena.allocate(bind_payload.data(), bind_payload.size(), bind_intent);
        require(reused.result.outcome == PlacementOutcome::Honored && reused.lease != nullptr,
                "reused bind arena slot could not be verified");
        require(reused.lease->data() == first_slot,
                "released bind slot was not reused by the bounded free list");

        if (nodes.size() >= 2) {
            const std::vector<uint8_t> interleave_payload =
                make_payload(std::max<std::size_t>(page_size * 64U, 256U * 1024U));
            const PlacementIntent interleave_intent{
                PlacementMode::Interleave, std::nullopt,
                static_cast<uint64_t>(interleave_payload.size())
            };
            auto interleaved = arena.allocate(
                interleave_payload.data(), interleave_payload.size(), interleave_intent);
            require(interleaved.result.outcome == PlacementOutcome::Honored,
                    "multi-node interleave was not verified across at least two nodes");
            require(!interleaved.result.applied_numa_node.has_value(),
                    "interleave result must not claim a single applied node");
            require(!interleaved.result.reason.has_value(),
                    "honored interleave unexpectedly carried a reason");
            require(interleaved.lease != nullptr &&
                    std::equal(interleave_payload.begin(), interleave_payload.end(),
                               interleaved.lease->data()),
                    "interleaved arena payload differs from the source payload");
        } else {
            const std::vector<uint8_t> interleave_payload = make_payload(page_size * 2U);
            const PlacementIntent interleave_intent{
                PlacementMode::Interleave, std::nullopt,
                static_cast<uint64_t>(interleave_payload.size())
            };
            const auto interleaved = arena.allocate(
                interleave_payload.data(), interleave_payload.size(), interleave_intent);
            require(interleaved.result.outcome == PlacementOutcome::Rejected &&
                    interleaved.result.reason == PlacementReason::NodeUnavailable,
                    "single-node host did not reject mandatory interleave");
        }

        std::cout << "numa_payload_arena_hardware_test passed on "
                  << nodes.size() << " allowed NUMA node(s)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "numa_payload_arena_hardware_test failed: "
                  << error.what() << '\n';
        return 1;
    }
}
