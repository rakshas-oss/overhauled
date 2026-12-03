// SPDX-License-Identifier: MIT
#include "wasm_handoff_executor.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>

using nvlink::broker::wasm_handoff::WasmHandoffExecutor;
using namespace std::chrono_literals;

int main() {
    {
        bool threw = false;
        try { WasmHandoffExecutor invalid(0, 1, 1); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    }

    std::mutex mutex;
    std::condition_variable gate;
    bool release = false;
    std::atomic<int> completed{0};

    {
        WasmHandoffExecutor executor(1, 2, 8);
        assert(executor.try_submit(4, [&] {
            std::unique_lock<std::mutex> lock(mutex);
            gate.wait(lock, [&] { return release; });
            ++completed;
        }));

        // Wait until the first task is running before filling the bounded queue.
        for (int i = 0; i < 1000 && executor.snapshot().active_tasks == 0; ++i)
            std::this_thread::sleep_for(1ms);
        assert(executor.snapshot().active_tasks == 1);
        assert(executor.try_submit(4, [&] { ++completed; }));
        assert(executor.try_submit(4, [&] { ++completed; }));
        assert(!executor.try_submit(1, [&] { ++completed; })); // task-count ceiling
        assert(!executor.try_submit(9, [&] { ++completed; })); // byte ceiling
        assert(!executor.try_submit(0, [&] { ++completed; }));
        assert(!executor.try_submit(1, {}));

        const auto full = executor.snapshot();
        assert(full.queued_tasks == 2);
        assert(full.retained_bytes == 8);
        assert(full.rejected_tasks == 4);

        {
            std::lock_guard<std::mutex> lock(mutex);
            release = true;
        }
        gate.notify_all();
        for (int i = 0; i < 1000 && completed.load() != 3; ++i)
            std::this_thread::sleep_for(1ms);
        assert(completed.load() == 3);

        // Exceptions are contained to the task; the worker remains usable.
        assert(executor.try_submit(1, [] { throw std::runtime_error("task failure"); }));
        assert(executor.try_submit(1, [&] { ++completed; }));
    }
    assert(completed.load() == 4);
    return 0;
}
