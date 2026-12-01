// SPDX-License-Identifier: MIT
#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nvlink::broker::wasm_handoff {

// Runs one configured, trusted worker executable per job. The executable and
// its arguments are operator configuration, never request-controlled data.
// Worker protocol: request bytes on stdin; response bytes on stdout.
struct WasmWorkerLimits {
    std::size_t maximum_concurrent_workers = 2;
    std::size_t maximum_input_bytes = 64U * 1024U * 1024U;
    std::size_t maximum_output_bytes = 64U * 1024U * 1024U;
    std::uint64_t address_space_bytes = 1024ULL * 1024ULL * 1024ULL;
    std::uint32_t cpu_time_seconds = 30;
    std::chrono::milliseconds wall_time{30000};
};

enum class WasmWorkerError {
    none,
    invalid_configuration,
    busy,
    input_limit,
    output_limit,
    timeout,
    spawn_failed,
    io_failed,
    worker_failed,
    unsupported_platform
};

struct WasmWorkerResult {
    WasmWorkerError error = WasmWorkerError::none;
    std::string message;
    std::vector<std::uint8_t> output;
    int exit_code = -1;

    explicit operator bool() const noexcept {
        return error == WasmWorkerError::none;
    }
};

class WasmWorkerSupervisor {
public:
    WasmWorkerSupervisor(std::string executable,
                         std::vector<std::string> arguments,
                         WasmWorkerLimits limits = {});
    WasmWorkerSupervisor(const WasmWorkerSupervisor&) = delete;
    WasmWorkerSupervisor& operator=(const WasmWorkerSupervisor&) = delete;

    // Admission is immediate. Saturation returns busy; there is no unbounded
    // queue and no work is run on the caller's scheduler/event-loop thread.
    WasmWorkerResult execute(const std::vector<std::uint8_t>& input);
    std::size_t active_workers() const noexcept;

private:
    std::string executable_;
    std::vector<std::string> arguments_;
    WasmWorkerLimits limits_;
    std::atomic<std::size_t> active_{0};
};

} // namespace nvlink::broker::wasm_handoff
