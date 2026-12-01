// SPDX-License-Identifier: MIT
#include "wasm_worker_supervisor.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::cerr << "CHECK failed: " #condition << " at " << __FILE__ << ':' << __LINE__ << "\n"; \
        std::exit(EXIT_FAILURE); \
    } \
} while (false)

int main(int argc, char** argv) {
    using namespace nvlink::broker::wasm_handoff;
#if defined(_WIN32)
    (void)argc;
    (void)argv;
    std::cout << "WASM worker supervisor test skipped on Windows\n";
    return EXIT_SUCCESS;
#else
    if (argc > 1 && std::string(argv[1]) == "--worker-echo") {
        char buffer[4096];
        for (;;) {
            const auto count = ::read(STDIN_FILENO, buffer, sizeof(buffer));
            if (count == 0) return 0;
            if (count < 0) return 2;
            std::size_t offset = 0;
            while (offset < static_cast<std::size_t>(count)) {
                const auto written = ::write(STDOUT_FILENO, buffer + offset,
                                             static_cast<std::size_t>(count) - offset);
                if (written <= 0) return 3;
                offset += static_cast<std::size_t>(written);
            }
        }
    }
    if (argc > 1 && std::string(argv[1]) == "--worker-sleep") {
        const pid_t descendant = ::fork();
        if (descendant == 0) {
            std::this_thread::sleep_for(std::chrono::seconds(5));
            _exit(0);
        }
        if (descendant < 0) return 4;
        std::this_thread::sleep_for(std::chrono::seconds(5));
        return 0;
    }
    WasmWorkerLimits limits;
    limits.maximum_concurrent_workers = 1;
    limits.maximum_input_bytes = 1024;
    limits.maximum_output_bytes = 1024;
    limits.wall_time = std::chrono::milliseconds(1500);
    limits.address_space_bytes = 256U * 1024U * 1024U;
    limits.cpu_time_seconds = 2;

    WasmWorkerSupervisor echo(argv[0], {"--worker-echo"}, limits);
    const std::vector<std::uint8_t> payload = {'b','o','u','n','d','e','d'};
    const auto echoed = echo.execute(payload);
    CHECK(echoed);
    CHECK(echoed.output == payload);
    CHECK(echo.active_workers() == 0);

    WasmWorkerSupervisor sleeper(argv[0], {"--worker-sleep"}, limits);
    WasmWorkerResult sleeping_result;
    std::thread running([&] { sleeping_result = sleeper.execute({}); });
    const auto admission_deadline = std::chrono::steady_clock::now() +
                                    std::chrono::seconds(1);
    while (sleeper.active_workers() == 0 &&
           std::chrono::steady_clock::now() < admission_deadline) {
        std::this_thread::yield();
    }
    CHECK(sleeper.active_workers() == 1);
    CHECK(sleeper.execute({}).error == WasmWorkerError::busy);
    running.join();
    const auto timed_out = sleeping_result;
    CHECK(timed_out.error == WasmWorkerError::timeout);
    CHECK(sleeper.active_workers() == 0);

    WasmWorkerLimits small_output = limits;
    small_output.maximum_output_bytes = 2;
    WasmWorkerSupervisor bounded(argv[0], {"--worker-echo"}, small_output);
    const auto overflow = bounded.execute(payload);
    CHECK(overflow.error == WasmWorkerError::output_limit);
    CHECK(bounded.active_workers() == 0);

    WasmWorkerLimits small_input = limits;
    small_input.maximum_input_bytes = 2;
    WasmWorkerSupervisor input_limited(argv[0], {"--worker-echo"}, small_input);
    CHECK(input_limited.execute(payload).error == WasmWorkerError::input_limit);

    std::cout << "WASM worker supervisor test passed\n";
    return EXIT_SUCCESS;
#endif
}
