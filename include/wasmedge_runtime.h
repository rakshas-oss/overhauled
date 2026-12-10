// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nvlink::wasm {

/// Optional WasmEdge execution adapter. Each operation creates a fresh VM;
/// no VM, guest memory, WASI capability, or mutable module state is shared
/// between calls.
class WasmEdgeRuntime {
public:
    struct Limits {
        std::size_t max_module_bytes = 16U * 1024U * 1024U;
        std::uint64_t max_memory_bytes = 256ULL * 1024ULL * 1024ULL;
        std::uint64_t max_stack_bytes = 1ULL * 1024ULL * 1024ULL;
    };

    WasmEdgeRuntime();
    explicit WasmEdgeRuntime(Limits limits);

    WasmEdgeRuntime(const WasmEdgeRuntime&) = delete;
    WasmEdgeRuntime& operator=(const WasmEdgeRuntime&) = delete;

    /// Parse and validate a core-Wasm module without executing it.
    bool validate_module(const std::vector<std::uint8_t>& wasm,
                         std::string* error) const;

    /// Execute an exported function with the deliberately narrow () -> i32 ABI.
    /// WASI and native plugins are not registered by this adapter.
    bool invoke_i32(const std::vector<std::uint8_t>& wasm,
                    const std::string& export_name,
                    std::int32_t* result,
                    std::string* error) const;

    const Limits& limits() const noexcept { return limits_; }

private:
    Limits limits_;
};

} // namespace nvlink::wasm
