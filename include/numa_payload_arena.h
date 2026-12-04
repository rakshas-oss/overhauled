// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#pragma once

#include "broker_protocol.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace nvlink::broker {

// Reusable, page-aligned storage for explicitly placed generic broker payloads.
// A lease pins the arena slot for the duration of request execution.
class NumaPayloadArena {
    struct State;

public:
    class Lease {
    public:
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease();

        const uint8_t* data() const noexcept;
        std::size_t size() const noexcept { return payload_size_; }

    private:
        friend class NumaPayloadArena;
        Lease(std::shared_ptr<State> state,
              std::size_t arena_index,
              std::size_t offset,
              std::size_t allocation_size,
              std::size_t payload_size);

        std::shared_ptr<State> state_;
        std::size_t arena_index_ = 0;
        std::size_t offset_ = 0;
        std::size_t allocation_size_ = 0;
        std::size_t payload_size_ = 0;
    };

    struct Allocation {
        std::unique_ptr<Lease> lease;
        PlacementResult result;
    };

    // Capacities are virtual arena limits; physical pages are committed only
    // as explicit placement requests touch their leased slots.
    explicit NumaPayloadArena(std::size_t bytes_per_node,
                              std::size_t total_bytes);
    ~NumaPayloadArena();

    NumaPayloadArena(const NumaPayloadArena&) = delete;
    NumaPayloadArena& operator=(const NumaPayloadArena&) = delete;

    Allocation allocate(const uint8_t* payload,
                        std::size_t payload_size,
                        const PlacementIntent& intent) const;

private:
    std::shared_ptr<State> state_;
};

} // namespace nvlink::broker
