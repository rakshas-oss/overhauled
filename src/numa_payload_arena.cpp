// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#include "numa_payload_arena.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <cerrno>
#include <linux/mempolicy.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#if defined(SYS_get_mempolicy) && defined(SYS_mbind) && defined(SYS_move_pages)
#define OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA 1
#else
#define OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA 0
#endif
#define OVERHAULED_HAS_WINDOWS_NUMA 0
#define OVERHAULED_HAS_MACOS_RESIDENCY 0
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 1
#endif
#include <windows.h>
#include <VersionHelpers.h>
#include <psapi.h>
#define OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA 0
#define OVERHAULED_HAS_WINDOWS_NUMA 1
#define OVERHAULED_HAS_MACOS_RESIDENCY 0
#elif defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#define OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA 0
#define OVERHAULED_HAS_WINDOWS_NUMA 0
#define OVERHAULED_HAS_MACOS_RESIDENCY 1
#else
#define OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA 0
#define OVERHAULED_HAS_WINDOWS_NUMA 0
#define OVERHAULED_HAS_MACOS_RESIDENCY 0
#endif

namespace nvlink::broker {
namespace {

constexpr std::size_t kMaxNumaNodeId = 4096;
constexpr std::size_t kMaxArenaNodes = 32;

PlacementResult placement_failure(const PlacementIntent& intent, PlacementReason reason) {
    return PlacementResult{
        intent.mode == PlacementMode::Prefer ? PlacementOutcome::Fallback
                                             : PlacementOutcome::Rejected,
        std::nullopt,
        reason
    };
}

#if OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA
constexpr std::size_t kNodemaskWords =
    (kMaxNumaNodeId + (sizeof(unsigned long) * 8U) - 1U) /
    (sizeof(unsigned long) * 8U);

using NodeMask = std::vector<unsigned long>;

void set_node(NodeMask* mask, uint32_t node) {
    const std::size_t bits = sizeof(unsigned long) * 8U;
    (*mask)[node / bits] |= (1UL << (node % bits));
}

bool has_node(const NodeMask& mask, uint32_t node) {
    const std::size_t bits = sizeof(unsigned long) * 8U;
    return node < kMaxNumaNodeId &&
           (mask[node / bits] & (1UL << (node % bits))) != 0;
}

bool query_allowed_nodes(std::vector<uint32_t>* nodes) {
    NodeMask mask(kNodemaskWords, 0UL);
    if (::syscall(SYS_get_mempolicy, nullptr, mask.data(),
                  static_cast<unsigned long>(kMaxNumaNodeId), nullptr,
                  MPOL_F_MEMS_ALLOWED) != 0) {
        return false;
    }

    for (std::size_t node = 0; node < kMaxNumaNodeId; ++node) {
        if (has_node(mask, static_cast<uint32_t>(node))) {
            nodes->push_back(static_cast<uint32_t>(node));
        }
    }
    return !nodes->empty();
}

bool bind_mapping(void* address,
                  std::size_t bytes,
                  int mode,
                  const std::vector<uint32_t>& nodes) {
    NodeMask mask(kNodemaskWords, 0UL);
    for (const uint32_t node : nodes) {
        if (node >= kMaxNumaNodeId) return false;
        set_node(&mask, node);
    }
    return ::syscall(SYS_mbind, address, static_cast<unsigned long>(bytes), mode,
                     mask.data(), static_cast<unsigned long>(kMaxNumaNodeId), 0UL) == 0;
}
#endif

} // namespace

struct NumaPayloadArena::State {
    struct FreeRange {
        std::size_t offset = 0;
        std::size_t length = 0;
    };

    struct Arena {
        void* base = nullptr;
        std::size_t capacity = 0;
        std::optional<uint32_t> node;
        bool interleaved = false;
        mutable std::mutex mutex;
        std::vector<FreeRange> free_ranges;

        std::optional<std::size_t> reserve(std::size_t bytes) {
            std::lock_guard<std::mutex> lock(mutex);
            for (std::size_t i = 0; i < free_ranges.size(); ++i) {
                if (free_ranges[i].length < bytes) continue;
                const std::size_t offset = free_ranges[i].offset;
                free_ranges[i].offset += bytes;
                free_ranges[i].length -= bytes;
                if (free_ranges[i].length == 0) {
                    free_ranges.erase(free_ranges.begin() + static_cast<std::ptrdiff_t>(i));
                }
                return offset;
            }
            return std::nullopt;
        }

        void release(std::size_t offset, std::size_t bytes) noexcept {
            std::lock_guard<std::mutex> lock(mutex);
            auto it = std::lower_bound(
                free_ranges.begin(), free_ranges.end(), offset,
                [](const FreeRange& range, std::size_t value) {
                    return range.offset < value;
                });
            it = free_ranges.insert(it, FreeRange{offset, bytes});

            if (it != free_ranges.begin()) {
                auto previous = it - 1;
                if (previous->offset + previous->length == it->offset) {
                    previous->length += it->length;
                    it = free_ranges.erase(it);
                    it = previous;
                }
            }
            if (it + 1 != free_ranges.end() &&
                it->offset + it->length == (it + 1)->offset) {
                it->length += (it + 1)->length;
                free_ranges.erase(it + 1);
            }
        }
    };

    std::size_t page_size = 0;
    std::vector<std::unique_ptr<Arena>> arenas;
    std::map<uint32_t, std::size_t> node_arenas;
    std::optional<std::size_t> interleave_arena;
    std::optional<std::size_t> residency_arena;
    bool initialized = false;
    std::once_flag initialize_once;
    std::size_t configured_bytes_per_node = 0;
    std::size_t configured_total_bytes = 0;

    void cleanup() noexcept {
        for (auto& arena : arenas) {
            if (!arena || arena->base == nullptr) continue;
#if OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA || OVERHAULED_HAS_MACOS_RESIDENCY
            ::munmap(arena->base, arena->capacity);
#elif OVERHAULED_HAS_WINDOWS_NUMA
            ::VirtualFree(arena->base, 0, MEM_RELEASE);
#endif
            arena->base = nullptr;
        }
        arenas.clear();
        node_arenas.clear();
        interleave_arena.reset();
        residency_arena.reset();
        initialized = false;
    }

    ~State() {
        cleanup();
    }

    std::size_t add_arena(std::size_t bytes,
                          const std::vector<uint32_t>& nodes,
                          int policy,
                          std::optional<uint32_t> node,
                          bool interleaved) {
#if OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA
        if (bytes < page_size || nodes.empty()) {
            return std::numeric_limits<std::size_t>::max();
        }
        bytes = (bytes / page_size) * page_size;
        void* memory = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (memory == MAP_FAILED) return std::numeric_limits<std::size_t>::max();
        if (!bind_mapping(memory, bytes, policy, nodes)) {
            ::munmap(memory, bytes);
            return std::numeric_limits<std::size_t>::max();
        }
        auto arena = std::make_unique<Arena>();
        arena->base = memory;
        arena->capacity = bytes;
        arena->node = node;
        arena->interleaved = interleaved;
        try {
            // Keep Lease destruction allocation-free; the maximum number of
            // disjoint live ranges cannot exceed the page count.
            arena->free_ranges.reserve(bytes / page_size);
            arena->free_ranges.push_back(FreeRange{0, bytes});
            arenas.push_back(std::move(arena));
        } catch (...) {
            ::munmap(memory, bytes);
            return std::numeric_limits<std::size_t>::max();
        }
        return arenas.size() - 1;
#elif OVERHAULED_HAS_WINDOWS_NUMA
        (void)policy;
        (void)interleaved;
        if (bytes < page_size || !node || *node > 63U) {
            return std::numeric_limits<std::size_t>::max();
        }
        bytes = (bytes / page_size) * page_size;
        void* memory = ::VirtualAllocExNuma(
            ::GetCurrentProcess(), nullptr, bytes,
            MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, static_cast<DWORD>(*node));
        if (memory == nullptr) return std::numeric_limits<std::size_t>::max();
        auto arena = std::make_unique<Arena>();
        arena->base = memory;
        arena->capacity = bytes;
        arena->node = node;
        try {
            arena->free_ranges.reserve(bytes / page_size);
            arena->free_ranges.push_back(FreeRange{0, bytes});
            arenas.push_back(std::move(arena));
        } catch (...) {
            ::VirtualFree(memory, 0, MEM_RELEASE);
            return std::numeric_limits<std::size_t>::max();
        }
        return arenas.size() - 1;
#elif OVERHAULED_HAS_MACOS_RESIDENCY
        (void)nodes;
        (void)policy;
        (void)node;
        (void)interleaved;
        if (bytes < page_size) return std::numeric_limits<std::size_t>::max();
        bytes = (bytes / page_size) * page_size;
        void* memory = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANON, -1, 0);
        if (memory == MAP_FAILED) return std::numeric_limits<std::size_t>::max();
        auto arena = std::make_unique<Arena>();
        arena->base = memory;
        arena->capacity = bytes;
        try {
            arena->free_ranges.reserve(bytes / page_size);
            arena->free_ranges.push_back(FreeRange{0, bytes});
            arenas.push_back(std::move(arena));
        } catch (...) {
            ::munmap(memory, bytes);
            return std::numeric_limits<std::size_t>::max();
        }
        return arenas.size() - 1;
#else
        (void)bytes;
        (void)nodes;
        (void)policy;
        (void)node;
        (void)interleaved;
        return std::numeric_limits<std::size_t>::max();
#endif
    }

    bool initialize(std::size_t bytes_per_node, std::size_t total_bytes) {
#if OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA
        const long page = ::sysconf(_SC_PAGESIZE);
        if (page <= 0 || bytes_per_node == 0 || total_bytes == 0) return false;
        page_size = static_cast<std::size_t>(page);

        std::vector<uint32_t> allowed_nodes;
        if (!query_allowed_nodes(&allowed_nodes)) return false;
        if (allowed_nodes.size() > kMaxArenaNodes) {
            allowed_nodes.resize(kMaxArenaNodes);
        }

        const std::size_t per_node_budget = std::min(
            bytes_per_node,
            total_bytes / (allowed_nodes.size() + 1U));
        const std::size_t aligned_per_node =
            (per_node_budget / page_size) * page_size;
        if (aligned_per_node < page_size) return false;

        std::vector<uint32_t> initialized_nodes;
        for (const uint32_t node : allowed_nodes) {
            const std::size_t index = add_arena(
                aligned_per_node, {node}, MPOL_BIND, node, false);
            if (index != std::numeric_limits<std::size_t>::max()) {
                node_arenas.emplace(node, index);
                initialized_nodes.push_back(node);
            }
        }

        if (initialized_nodes.size() >= 2) {
            const std::size_t remaining =
                total_bytes - (aligned_per_node * initialized_nodes.size());
            const std::size_t interleave_budget =
                std::min(bytes_per_node, remaining);
            const std::size_t aligned_interleave =
                (interleave_budget / page_size) * page_size;
            if (aligned_interleave >= page_size) {
                const std::size_t index = add_arena(
                    aligned_interleave, initialized_nodes, MPOL_INTERLEAVE,
                    std::nullopt, true);
                if (index != std::numeric_limits<std::size_t>::max()) {
                    interleave_arena = index;
                }
            }
        }
        initialized = !node_arenas.empty();
        return initialized;
#elif OVERHAULED_HAS_WINDOWS_NUMA
        (void)total_bytes;
        if (!::IsWindows8OrGreater() || bytes_per_node == 0) return false;
        SYSTEM_INFO system_info{};
        ::GetSystemInfo(&system_info);
        if (system_info.dwPageSize == 0) return false;
        page_size = static_cast<std::size_t>(system_info.dwPageSize);

        ULONG highest_node = 0;
        if (!::GetNumaHighestNodeNumber(&highest_node)) return false;
        const ULONG last_verifiable_node = std::min<ULONG>(highest_node, 63U);
        std::vector<uint32_t> nodes;
        for (ULONG node = 0; node <= last_verifiable_node; ++node) {
            ULONGLONG available_bytes = 0;
            if (::GetNumaAvailableMemoryNodeEx(
                    static_cast<USHORT>(node), &available_bytes) &&
                available_bytes != 0) {
                nodes.push_back(static_cast<uint32_t>(node));
            }
        }
        if (nodes.empty()) return false;
        if (nodes.size() > kMaxArenaNodes) nodes.resize(kMaxArenaNodes);

        const std::size_t per_node_budget =
            std::min(bytes_per_node, total_bytes / nodes.size());
        const std::size_t aligned_per_node =
            (per_node_budget / page_size) * page_size;
        if (aligned_per_node < page_size) return false;

        for (const uint32_t node : nodes) {
            const std::size_t index = add_arena(
                aligned_per_node, {node}, 0, node, false);
            if (index != std::numeric_limits<std::size_t>::max()) {
                node_arenas.emplace(node, index);
            }
        }
        initialized = !node_arenas.empty();
        return initialized;
#elif OVERHAULED_HAS_MACOS_RESIDENCY
        if (bytes_per_node == 0 || total_bytes == 0) return false;
        const long page = ::sysconf(_SC_PAGESIZE);
        if (page <= 0) return false;
        page_size = static_cast<std::size_t>(page);
        const std::size_t budget = std::min(bytes_per_node, total_bytes);
        const std::size_t aligned_budget = (budget / page_size) * page_size;
        if (aligned_budget < page_size) return false;
        const std::size_t index = add_arena(
            aligned_budget, {}, 0, std::nullopt, false);
        if (index == std::numeric_limits<std::size_t>::max()) return false;
        residency_arena = index;
        initialized = true;
        return true;
#else
        (void)bytes_per_node;
        (void)total_bytes;
        return false;
#endif
    }

    bool verify(const Arena& arena,
                std::size_t offset,
                std::size_t allocation_size) const {
#if OVERHAULED_HAS_VERIFIABLE_LINUX_NUMA
        if (page_size == 0 || allocation_size == 0) return false;
        const std::size_t count = allocation_size / page_size;
        std::vector<void*> pages;
        std::vector<int> status(count, -1);
        pages.reserve(count);
        auto* first = static_cast<uint8_t*>(arena.base) + offset;
        for (std::size_t i = 0; i < count; ++i) {
            pages.push_back(first + i * page_size);
        }

        if (::syscall(SYS_move_pages, 0, static_cast<unsigned long>(count),
                      pages.data(), nullptr, status.data(), 0) != 0) {
            return false;
        }

        std::size_t observed_nodes = 0;
        std::array<uint64_t, kMaxNumaNodeId / 64U> seen{};
        for (const int actual_node : status) {
            if (actual_node < 0 ||
                static_cast<std::size_t>(actual_node) >= kMaxNumaNodeId) {
                return false;
            }
            if (arena.interleaved) {
                const uint32_t node = static_cast<uint32_t>(actual_node);
                if (node_arenas.find(node) == node_arenas.end()) return false;
                const uint64_t bit = uint64_t{1} << (node % 64U);
                uint64_t& word = seen[node / 64U];
                if ((word & bit) == 0) {
                    word |= bit;
                    ++observed_nodes;
                }
            } else if (!arena.node || actual_node != static_cast<int>(*arena.node)) {
                return false;
            }
        }
        return !arena.interleaved || observed_nodes >= 2;
#elif OVERHAULED_HAS_WINDOWS_NUMA
        if (page_size == 0 || allocation_size == 0 || !arena.node) return false;
        const std::size_t count = allocation_size / page_size;
        if (count > std::numeric_limits<DWORD>::max() /
                        sizeof(PSAPI_WORKING_SET_EX_INFORMATION)) {
            return false;
        }
        std::vector<PSAPI_WORKING_SET_EX_INFORMATION> pages(count);
        const auto* first = static_cast<const uint8_t*>(arena.base) + offset;
        for (std::size_t i = 0; i < count; ++i) {
            pages[i].VirtualAddress = const_cast<uint8_t*>(first + i * page_size);
            pages[i].VirtualAttributes.Flags = 0;
        }
        const DWORD bytes = static_cast<DWORD>(
            count * sizeof(PSAPI_WORKING_SET_EX_INFORMATION));
        if (!::QueryWorkingSetEx(::GetCurrentProcess(), pages.data(), bytes)) {
            return false;
        }
        for (const auto& page : pages) {
            if (!page.VirtualAttributes.Valid ||
                page.VirtualAttributes.Node != *arena.node) {
                return false;
            }
        }
        return true;
#elif OVERHAULED_HAS_MACOS_RESIDENCY
        if (page_size == 0 || allocation_size == 0) return false;
        const std::size_t count = allocation_size / page_size;
        std::vector<unsigned char> residency(count, 0);
        const auto* address = static_cast<const char*>(arena.base) + offset;
        if (::mincore(const_cast<char*>(address), allocation_size,
                      residency.data()) != 0) {
            return false;
        }
        return std::all_of(residency.begin(), residency.end(),
                           [](unsigned char state) {
                               return (state & MINCORE_INCORE) != 0;
                           });
#else
        (void)arena;
        (void)offset;
        (void)allocation_size;
        return false;
#endif
    }

    void release(std::size_t arena_index,
                 std::size_t offset,
                 std::size_t allocation_size) noexcept {
        if (arena_index < arenas.size() && arenas[arena_index]) {
            arenas[arena_index]->release(offset, allocation_size);
        }
    }
};

NumaPayloadArena::Lease::Lease(std::shared_ptr<State> state,
                               std::vector<Segment> segments,
                               std::size_t payload_size)
    : state_(std::move(state)),
      segments_(std::move(segments)),
      payload_size_(payload_size) {}

NumaPayloadArena::Lease::~Lease() {
    if (!state_) return;
    for (const auto& segment : segments_) {
        state_->release(segment.arena_index, segment.offset,
                        segment.allocation_size);
    }
}

const uint8_t* NumaPayloadArena::Lease::data() const noexcept {
    if (!state_ || segments_.size() != 1) return nullptr;
    const auto& segment = segments_.front();
    if (segment.arena_index >= state_->arenas.size() ||
        segment.payload_offset != 0 || segment.payload_size != payload_size_) {
        return nullptr;
    }
    const auto& arena = state_->arenas[segment.arena_index];
    if (!arena || arena->base == nullptr) return nullptr;
    return static_cast<const uint8_t*>(arena->base) + segment.offset;
}

bool NumaPayloadArena::Lease::copy_to(std::size_t offset,
                                      uint8_t* destination,
                                      std::size_t bytes) const noexcept {
    if (!state_ || (destination == nullptr && bytes != 0) ||
        offset > payload_size_ || bytes > payload_size_ - offset) {
        return false;
    }
    if (bytes == 0) return true;

    const std::size_t requested_end = offset + bytes;
    std::size_t copied = 0;
    for (const auto& segment : segments_) {
        const std::size_t segment_end = segment.payload_offset + segment.payload_size;
        const std::size_t begin = std::max(offset, segment.payload_offset);
        const std::size_t end = std::min(requested_end, segment_end);
        if (begin >= end) continue;
        if (segment.arena_index >= state_->arenas.size()) return false;
        const auto& arena = state_->arenas[segment.arena_index];
        if (!arena || arena->base == nullptr) return false;

        const auto* source = static_cast<const uint8_t*>(arena->base) +
                             segment.offset + (begin - segment.payload_offset);
        std::memcpy(destination + (begin - offset), source, end - begin);
        copied += end - begin;
    }
    return copied == bytes;
}

NumaPayloadArena::NumaPayloadArena(std::size_t bytes_per_node,
                                   std::size_t total_bytes)
    : state_(std::make_shared<State>()) {
    state_->configured_bytes_per_node = bytes_per_node;
    state_->configured_total_bytes = total_bytes;
}

NumaPayloadArena::~NumaPayloadArena() = default;

NumaPayloadArena::Allocation NumaPayloadArena::allocate(
    const uint8_t* payload,
    std::size_t payload_size,
    const PlacementIntent& intent) const {
    auto fail = [&intent](PlacementReason reason) {
        return Allocation{nullptr, placement_failure(intent, reason)};
    };

    if (!state_) {
        return fail(PlacementReason::AllocatorUnavailable);
    }
    try {
        std::call_once(state_->initialize_once, [state = state_]() {
            try {
                state->initialize(state->configured_bytes_per_node,
                                   state->configured_total_bytes);
            } catch (...) {
                state->cleanup();
            }
        });
    } catch (...) {
        return fail(PlacementReason::AllocatorUnavailable);
    }
    if (!state_->initialized) {
        return fail(PlacementReason::AllocatorUnavailable);
    }
    if (payload == nullptr || payload_size == 0 || intent.max_bytes < payload_size) {
        return fail(PlacementReason::SizeLimit);
    }

#if OVERHAULED_HAS_MACOS_RESIDENCY
    // macOS exposes page residency through mincore, but no public NUMA node
    // allocator or page-to-node query. Use a bounded resident-page arena as a
    // best-effort prefer fallback; never claim a node was selected or verified.
    if (!state_->residency_arena) {
        return fail(PlacementReason::NodeUnavailable);
    }
    {
        const std::size_t arena_index = *state_->residency_arena;
        auto& arena = *state_->arenas[arena_index];
        const std::size_t pages =
            payload_size / state_->page_size +
            (payload_size % state_->page_size == 0 ? 0U : 1U);
        if (pages > std::numeric_limits<std::size_t>::max() / state_->page_size) {
            return fail(PlacementReason::SizeLimit);
        }
        const std::size_t allocation_size = pages * state_->page_size;
        std::optional<std::size_t> offset;
        try {
            offset = arena.reserve(allocation_size);
            if (!offset) return fail(PlacementReason::MemoryQuota);
            auto* destination = static_cast<uint8_t*>(arena.base) + *offset;
            std::memcpy(destination, payload, payload_size);
            if (!state_->verify(arena, *offset, allocation_size)) {
                arena.release(*offset, allocation_size);
                return fail(PlacementReason::PlacementFailed);
            }
            std::vector<Lease::Segment> segments;
            segments.push_back(Lease::Segment{
                arena_index, *offset, allocation_size, 0, payload_size});
            auto lease = std::unique_ptr<Lease>(
                new Lease(state_, std::move(segments), payload_size));
            return Allocation{std::move(lease),
                              placement_failure(intent, PlacementReason::NodeUnavailable)};
        } catch (...) {
            if (offset) arena.release(*offset, allocation_size);
            return fail(PlacementReason::PlacementFailed);
        }
    }
#endif

#if OVERHAULED_HAS_WINDOWS_NUMA
    if (intent.mode == PlacementMode::Interleave) {
        if (state_->node_arenas.size() < 2) {
            return fail(PlacementReason::NodeUnavailable);
        }
        constexpr std::size_t kStripePages = 16;
        if (state_->page_size > std::numeric_limits<std::size_t>::max() /
                                    kStripePages) {
            return fail(PlacementReason::SizeLimit);
        }
        const std::size_t stripe_bytes = state_->page_size * kStripePages;
        if (payload_size < stripe_bytes * 2U) {
            return fail(PlacementReason::SizeLimit);
        }

        std::vector<Lease::Segment> segments;
        const std::size_t segment_count =
            payload_size / stripe_bytes +
            (payload_size % stripe_bytes == 0 ? 0U : 1U);
        try {
            segments.reserve(segment_count);
            std::size_t payload_offset = 0;
            std::size_t stripe_index = 0;
            while (payload_offset < payload_size) {
                auto node_it = state_->node_arenas.begin();
                std::advance(node_it, static_cast<std::ptrdiff_t>(
                    stripe_index % state_->node_arenas.size()));
                const std::size_t arena_index = node_it->second;
                auto& arena = *state_->arenas[arena_index];
                const std::size_t segment_payload_size =
                    std::min(stripe_bytes, payload_size - payload_offset);
                const std::size_t segment_pages =
                    segment_payload_size / state_->page_size +
                    (segment_payload_size % state_->page_size == 0 ? 0U : 1U);
                const std::size_t allocation_size = segment_pages * state_->page_size;
                const auto offset = arena.reserve(allocation_size);
                if (!offset) {
                    for (const auto& segment : segments) {
                        state_->release(segment.arena_index, segment.offset,
                                        segment.allocation_size);
                    }
                    return fail(PlacementReason::MemoryQuota);
                }

                auto* destination = static_cast<uint8_t*>(arena.base) + *offset;
                std::memcpy(destination, payload + payload_offset,
                            segment_payload_size);
                if (!state_->verify(arena, *offset, allocation_size)) {
                    arena.release(*offset, allocation_size);
                    for (const auto& segment : segments) {
                        state_->release(segment.arena_index, segment.offset,
                                        segment.allocation_size);
                    }
                    return fail(PlacementReason::PlacementFailed);
                }

                segments.push_back(Lease::Segment{
                    arena_index, *offset, allocation_size,
                    payload_offset, segment_payload_size});
                payload_offset += segment_payload_size;
                ++stripe_index;
            }

            PlacementResult result{
                PlacementOutcome::Honored, std::nullopt, std::nullopt};
            auto lease = std::unique_ptr<Lease>(
                new Lease(state_, std::move(segments), payload_size));
            return Allocation{std::move(lease), result};
        } catch (...) {
            for (const auto& segment : segments) {
                state_->release(segment.arena_index, segment.offset,
                                segment.allocation_size);
            }
            return fail(PlacementReason::PlacementFailed);
        }
    }
#endif

    std::size_t arena_index = std::numeric_limits<std::size_t>::max();
    uint32_t requested_node = 0;
    if (intent.mode == PlacementMode::Interleave) {
        if (!state_->interleave_arena) {
            return fail(PlacementReason::NodeUnavailable);
        }
        if (payload_size < state_->page_size * 2U) {
            return fail(PlacementReason::SizeLimit);
        }
        arena_index = *state_->interleave_arena;
    } else {
        if (!intent.numa_node) {
            return fail(PlacementReason::NodeUnavailable);
        }
        requested_node = *intent.numa_node;
        const auto it = state_->node_arenas.find(requested_node);
        if (it == state_->node_arenas.end()) {
            return fail(PlacementReason::NodeUnavailable);
        }
        arena_index = it->second;
    }

    auto& arena = *state_->arenas[arena_index];
    const std::size_t pages =
        payload_size / state_->page_size +
        (payload_size % state_->page_size == 0 ? 0U : 1U);
    if (pages > std::numeric_limits<std::size_t>::max() / state_->page_size) {
        return fail(PlacementReason::SizeLimit);
    }
    const std::size_t allocation_size = pages * state_->page_size;
    std::optional<std::size_t> offset;
    try {
        offset = arena.reserve(allocation_size);
        if (!offset) return fail(PlacementReason::MemoryQuota);

        auto* destination = static_cast<uint8_t*>(arena.base) + *offset;
        std::memcpy(destination, payload, payload_size);
        if (!state_->verify(arena, *offset, allocation_size)) {
            arena.release(*offset, allocation_size);
            return fail(PlacementReason::PlacementFailed);
        }

        std::vector<Lease::Segment> segments;
        segments.push_back(Lease::Segment{
            arena_index, *offset, allocation_size, 0, payload_size});
        PlacementResult result{
            PlacementOutcome::Honored,
            arena.interleaved ? std::nullopt : std::optional<uint32_t>(requested_node),
            std::nullopt
        };
        auto lease = std::unique_ptr<Lease>(
            new Lease(state_, std::move(segments), payload_size));
        return Allocation{std::move(lease), result};
    } catch (...) {
        if (offset) arena.release(*offset, allocation_size);
        return fail(PlacementReason::PlacementFailed);
    }
}

} // namespace nvlink::broker
