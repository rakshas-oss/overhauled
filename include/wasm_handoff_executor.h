// SPDX-License-Identifier: MIT
#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace nvlink::broker::wasm_handoff {

// A dedicated, bounded execution lane for expensive deployment-control work.
// It is intentionally independent of broker/crawler worker queues. Submission
// is non-blocking and fails closed when either the task or byte budget is full.
class WasmHandoffExecutor {
public:
    using Task = std::function<void()>;

    struct Snapshot {
        std::size_t queued_tasks;
        std::size_t retained_bytes;
        std::size_t active_tasks;
        std::size_t accepted_tasks;
        std::size_t rejected_tasks;
    };

    WasmHandoffExecutor(std::size_t worker_count,
                        std::size_t maximum_queued_tasks,
                        std::size_t maximum_queued_bytes);
    WasmHandoffExecutor(const WasmHandoffExecutor&) = delete;
    WasmHandoffExecutor& operator=(const WasmHandoffExecutor&) = delete;
    ~WasmHandoffExecutor();

    // byte_cost is the caller-accounted retained request/artifact memory.
    // This method never waits for queue capacity or task completion.
    bool try_submit(std::size_t byte_cost, Task task) noexcept;
    Snapshot snapshot() const noexcept;

private:
    struct Entry {
        std::size_t byte_cost;
        Task task;
    };

    void worker_loop() noexcept;

    const std::size_t maximum_queued_tasks_;
    const std::size_t maximum_queued_bytes_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Entry> queue_;
    std::vector<std::thread> workers_;
    std::size_t retained_bytes_ = 0;
    std::size_t active_ = 0;
    std::size_t accepted_ = 0;
    std::size_t rejected_ = 0;
    bool stopping_ = false;
};

} // namespace nvlink::broker::wasm_handoff
