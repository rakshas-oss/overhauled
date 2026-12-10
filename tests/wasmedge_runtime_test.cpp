// SPDX-License-Identifier: MIT
#include "wasmedge_runtime.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::cerr << "CHECK failed: " #condition << " at " << __FILE__ << ':' << __LINE__ << "\\n"; \
        std::exit(EXIT_FAILURE); \
    } \
} while (false)

int main() {
    // Core-Wasm module exporting run: () -> i32 { 42 }.
    const std::vector<std::uint8_t> module = {
        0x00,0x61,0x73,0x6d,0x01,0x00,0x00,0x00,
        0x01,0x05,0x01,0x60,0x00,0x01,0x7f,
        0x03,0x02,0x01,0x00,
        0x07,0x07,0x01,0x03,0x72,0x75,0x6e,0x00,0x00,
        0x0a,0x06,0x01,0x04,0x00,0x41,0x2a,0x0b
    };
    nvlink::wasm::WasmEdgeRuntime runtime;
    std::string error;
    CHECK(runtime.validate_module(module, &error));
    std::int32_t value = 0;
    CHECK(runtime.invoke_i32(module, "run", &value, &error));
    CHECK(value == 42);

    const std::vector<std::uint8_t> invalid = {0x00, 0x01, 0x02, 0x03};
    CHECK(!runtime.validate_module(invalid, &error));
    CHECK(!runtime.invoke_i32(module, "missing", &value, &error));

    nvlink::wasm::WasmEdgeRuntime::Limits limits;
    limits.max_module_bytes = 8;
    nvlink::wasm::WasmEdgeRuntime bounded(limits);
    CHECK(!bounded.validate_module(module, &error));

    std::cout << "WasmEdge runtime test passed\\n";
    return EXIT_SUCCESS;
}
