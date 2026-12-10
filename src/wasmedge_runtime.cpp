// SPDX-License-Identifier: MIT
#include "wasmedge_runtime.h"

#include <wasmedge/wasmedge.h>

#include <limits>
#include <mutex>
#include <string>
#include <stdexcept>

namespace nvlink::wasm {
namespace {

std::mutex& vm_creation_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::string result_message(const WasmEdge_Result& result) {
    const char* message = WasmEdge_ResultGetMessage(result);
    return message ? std::string(message) : std::string("unknown WasmEdge error");
}

class VmHandle {
public:
    explicit VmHandle(const WasmEdgeRuntime::Limits& limits) {
        const auto pages = (limits.max_memory_bytes + 65535ULL) / 65536ULL;
        if (pages == 0 || pages > std::numeric_limits<std::uint32_t>::max()) {
            return;
        }
        WasmEdge_ConfigureContext* config = WasmEdge_ConfigureCreate();
        if (!config) return;
        WasmEdge_ConfigureSetMaxMemoryPage(config, static_cast<std::uint32_t>(pages));
        WasmEdge_ConfigureSetMaxStackSize(config, limits.max_stack_bytes);
        {
            std::lock_guard<std::mutex> lock(vm_creation_mutex());
            vm_ = WasmEdge_VMCreate(config, nullptr);
        }
        WasmEdge_ConfigureDelete(config);
    }

    ~VmHandle() {
        if (vm_) WasmEdge_VMDelete(vm_);
    }

    WasmEdge_VMContext* get() const noexcept { return vm_; }

private:
    WasmEdge_VMContext* vm_ = nullptr;
};

bool check_input(const WasmEdgeRuntime::Limits& limits,
                 const std::vector<std::uint8_t>& wasm,
                 std::string* error) {
    if (wasm.empty()) {
        if (error) *error = "module binary is empty";
        return false;
    }
    if (wasm.size() > limits.max_module_bytes ||
        wasm.size() > std::numeric_limits<std::uint32_t>::max()) {
        if (error) *error = "module binary exceeds configured byte limit";
        return false;
    }
    if (error) error->clear();
    return true;
}

} // namespace

WasmEdgeRuntime::WasmEdgeRuntime() : WasmEdgeRuntime(Limits{}) {}

WasmEdgeRuntime::WasmEdgeRuntime(Limits limits) : limits_(limits) {
    if (limits_.max_module_bytes == 0 || limits_.max_memory_bytes < 65536 ||
        limits_.max_stack_bytes == 0) {
        throw std::invalid_argument("WasmEdge limits must be non-zero and memory must allow one page");
    }
}

bool WasmEdgeRuntime::validate_module(
    const std::vector<std::uint8_t>& wasm, std::string* error) const {
    if (!check_input(limits_, wasm, error)) return false;
    VmHandle vm(limits_);
    if (!vm.get()) {
        if (error) *error = "failed to create WasmEdge VM";
        return false;
    }
    auto status = WasmEdge_VMLoadWasmFromBytes(
        vm.get(), WasmEdge_BytesWrap(wasm.data(), static_cast<std::uint32_t>(wasm.size())));
    if (!WasmEdge_ResultOK(status)) {
        if (error) *error = "WasmEdge load failed: " + result_message(status);
        return false;
    }
    status = WasmEdge_VMValidate(vm.get());
    if (!WasmEdge_ResultOK(status)) {
        if (error) *error = "WasmEdge validation failed: " + result_message(status);
        return false;
    }
    if (error) error->clear();
    return true;
}

bool WasmEdgeRuntime::invoke_i32(
    const std::vector<std::uint8_t>& wasm, const std::string& export_name,
    std::int32_t* result, std::string* error) const {
    if (!result) {
        if (error) *error = "result pointer must not be null";
        return false;
    }
    if (export_name.empty()) {
        if (error) *error = "export name must not be empty";
        return false;
    }
    if (!check_input(limits_, wasm, error)) return false;

    VmHandle vm(limits_);
    if (!vm.get()) {
        if (error) *error = "failed to create WasmEdge VM";
        return false;
    }
    const WasmEdge_String function = WasmEdge_StringCreateByCString(export_name.c_str());
    WasmEdge_Value returned{};
    const auto status = WasmEdge_VMRunWasmFromBytes(
        vm.get(), WasmEdge_BytesWrap(wasm.data(), static_cast<std::uint32_t>(wasm.size())),
        function, nullptr, 0, &returned, 1);
    WasmEdge_StringDelete(function);
    if (!WasmEdge_ResultOK(status)) {
        if (error) *error = "WasmEdge execution failed: " + result_message(status);
        return false;
    }
    if (!WasmEdge_ValTypeIsI32(returned.Type)) {
        if (error) *error = "export result is not i32: " + export_name;
        return false;
    }
    *result = WasmEdge_ValueGetI32(returned);
    if (error) error->clear();
    return true;
}

} // namespace nvlink::wasm
