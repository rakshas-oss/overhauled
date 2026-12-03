// SPDX-License-Identifier: MIT
#include "wasm_handoff_executor.h"

#include <stdexcept>
#include <limits>
#include <utility>

namespace nvlink::broker::wasm_handoff {

WasmHandoffExecutor::WasmHandoffExecutor(std::size_t worker_count,
                                         std::size_t maximum_queued_tasks,
                                         std::size_t maximum_queued_bytes)
    : maximum_queued_tasks_(maximum_queued_tasks),
      maximum_queued_bytes_(maximum_queued_bytes) {
    if (worker_count == 0 || worker_count > 64 || maximum_queued_tasks == 0 ||
        maximum_queued_bytes == 0 || maximum_queued_tasks > 1048576 ||
        maximum_queued_bytes > static_cast<std::size_t>(1) * 1024U * 1024U * 1024U) {
        throw std::invalid_argument("handoff executor limits must be non-zero");
    }
    workers_.reserve(worker_count);
    try {
        for (std::size_t i = 0; i < worker_count; ++i) {
            workers_.emplace_back([this] { worker_loop(); });
        }
    } catch (...) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_all();
        for (auto& worker : workers_) {
            if (worker.joinable()) worker.join();
        }
        throw;
    }
}

WasmHandoffExecutor::~WasmHandoffExecutor() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_all();
    for (auto& worker : workers_) {
        if (worker.joinable()) worker.join();
    }
}

bool WasmHandoffExecutor::try_submit(std::size_t byte_cost,
                                     Task task) noexcept {
    if (!task || byte_cost == 0 || byte_cost > maximum_queued_bytes_) {
        std::lock_guard<std::mutex> lock(mutex_);
        ++rejected_;
        return false;
    }
    try {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_ || queue_.size() >= maximum_queued_tasks_ ||
                byte_cost > maximum_queued_bytes_ - queued_bytes_) {
                ++rejected_;
                return false;
            }
            queue_.push_back(Entry{byte_cost, std::move(task)});
            queued_bytes_ += byte_cost;
            ++accepted_;
        }
        ready_.notify_one();
        return true;
    } catch (...) {
        std::lock_guard<std::mutex> lock(mutex_);
        ++rejected_;
        return false;
    }
}

WasmHandoffExecutor::Snapshot WasmHandoffExecutor::snapshot() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return Snapshot{queue_.size(), queued_bytes_, active_, accepted_, rejected_};
}

void WasmHandoffExecutor::worker_loop() noexcept {
    for (;;) {
        Entry entry;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stopping_) return;
                continue;
            }
            entry = std::move(queue_.front());
            queue_.pop_front();
            queued_bytes_ -= entry.byte_cost;
            ++active_;
        }
        try {
            entry.task();
        } catch (...) {
            // A failed handoff task must not terminate a worker or the pool.
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            --active_;
        }
    }
}

} // namespace nvlink::broker::wasm_handoff
