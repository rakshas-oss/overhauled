// SPDX-License-Identifier: MIT
#include "qnn_sparse_spmv_executor.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <mutex>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace nvlink::math_fabric::sparse {
namespace {
constexpr const char* kProvider = "QNNExecutionProvider";
constexpr const char* kManifestMagic = "YQNNCSR1";
constexpr std::size_t kMaxManifestBytes = 4096;
constexpr std::uintmax_t kMaxModelBytes = 128U * 1024U * 1024U;

void hash_byte(std::uint64_t& hash, std::uint8_t byte) noexcept {
    hash ^= byte;
    hash *= 1099511628211ULL;
}
void hash_u64(std::uint64_t& hash, std::uint64_t value) noexcept {
    for (unsigned shift = 0; shift < 64; shift += 8)
        hash_byte(hash, static_cast<std::uint8_t>(value >> shift));
}
void hash_u32(std::uint64_t& hash, std::uint32_t value) noexcept {
    for (unsigned shift = 0; shift < 32; shift += 8)
        hash_byte(hash, static_cast<std::uint8_t>(value >> shift));
}
std::uint64_t matrix_fingerprint(CsrMatrixView matrix) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    hash_u64(hash, matrix.rows);
    hash_u64(hash, matrix.columns);
    hash_u64(hash, matrix.nonzeros);
    for (std::size_t i = 0; i <= matrix.rows; ++i)
        hash_u64(hash, static_cast<std::uint64_t>(matrix.row_offsets[i]));
    for (std::size_t i = 0; i < matrix.nonzeros; ++i)
        hash_u32(hash, matrix.column_indices[i]);
    for (std::size_t i = 0; i < matrix.nonzeros; ++i) {
        std::uint64_t bits = 0;
        static_assert(sizeof(bits) == sizeof(matrix.values[i]), "unexpected double size");
        std::memcpy(&bits, &matrix.values[i], sizeof(bits));
        hash_u64(hash, bits);
    }
    return hash;
}

struct Manifest {
    std::size_t rows = 0;
    std::size_t columns = 0;
    std::size_t nonzeros = 0;
    std::size_t padded_elements = 0;
    std::uint64_t fingerprint = 0;
    double calibration_error = 0.0;
    double max_abs_input = 0.0;
};

std::size_t parse_size(const std::unordered_map<std::string, std::string>& fields,
                       const char* key) {
    const auto it = fields.find(key);
    if (it == fields.end()) throw std::runtime_error(std::string("missing manifest field: ") + key);
    if (it->second.empty() || it->second.front() == '-')
        throw std::runtime_error(std::string("invalid manifest field: ") + key);
    std::size_t used = 0;
    const auto value = std::stoull(it->second, &used);
    if (used != it->second.size() || value > std::numeric_limits<std::size_t>::max())
        throw std::runtime_error(std::string("invalid manifest field: ") + key);
    return static_cast<std::size_t>(value);
}
Manifest load_manifest(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open QNN sparse SpMV manifest");
    std::string content(kMaxManifestBytes + 1U, '\0');
    in.read(content.data(), static_cast<std::streamsize>(content.size()));
    const auto read_bytes = static_cast<std::size_t>(in.gcount());
    if (read_bytes > kMaxManifestBytes)
        throw std::runtime_error("QNN sparse SpMV manifest exceeds size limit");
    if (in.bad()) throw std::runtime_error("failed reading QNN sparse SpMV manifest");
    content.resize(read_bytes);
    std::unordered_map<std::string, std::string> fields;
    std::istringstream lines(content);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.empty()) continue;
        const auto pos = line.find('=');
        if (pos == std::string::npos || pos == 0 || pos + 1 == line.size())
            throw std::runtime_error("malformed QNN sparse SpMV manifest");
        if (!fields.emplace(line.substr(0, pos), line.substr(pos + 1)).second)
            throw std::runtime_error("duplicate QNN sparse SpMV manifest field");
    }
    const auto magic = fields.find("magic");
    if (magic == fields.end() || magic->second != kManifestMagic)
        throw std::runtime_error("invalid QNN sparse SpMV manifest magic");
    Manifest m;
    m.rows = parse_size(fields, "rows");
    m.columns = parse_size(fields, "columns");
    m.nonzeros = parse_size(fields, "nonzeros");
    m.padded_elements = parse_size(fields, "padded_elements");
    const auto fp = fields.find("fingerprint");
    const auto err = fields.find("calibration_max_relative_error");
    const auto input_bound = fields.find("max_abs_input");
    if (fp == fields.end() || err == fields.end() || input_bound == fields.end())
        throw std::runtime_error("incomplete QNN sparse SpMV manifest");
    std::size_t used = 0;
    m.fingerprint = std::stoull(fp->second, &used, 16);
    if (used != fp->second.size()) throw std::runtime_error("invalid QNN matrix fingerprint");
    used = 0;
    m.calibration_error = std::stod(err->second, &used);
    if (used != err->second.size() || !std::isfinite(m.calibration_error)
        || m.calibration_error < 0.0 || m.calibration_error >= 1.0)
        throw std::runtime_error("invalid QNN calibration error measurement");
    used = 0;
    m.max_abs_input = std::stod(input_bound->second, &used);
    if (used != input_bound->second.size() || !std::isfinite(m.max_abs_input)
        || m.max_abs_input <= 0.0)
        throw std::runtime_error("invalid QNN calibration input bound");
    if (m.rows == 0 || m.columns == 0
        || m.rows > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())
        || m.columns > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())
        || m.padded_elements < m.nonzeros || m.padded_elements > 8000000U)
        throw std::runtime_error("invalid QNN matrix dimensions in manifest");
    return m;
}

Ort::ConstEpDevice find_htp_device(const std::vector<Ort::ConstEpDevice>& devices) {
    for (const auto& device : devices) {
        if (std::string(device.EpName()) == kProvider
            && device.Device().Type() == OrtHardwareDeviceType_NPU)
            return device;
    }
    throw std::runtime_error("ONNX Runtime QNN provider did not expose an HTP/NPU device");
}
} // namespace

struct QnnHtpSparseSpmvExecutor::Impl {
    Impl(const std::string& model_path, const std::string& manifest_path,
         const std::string& provider_library)
        : manifest(load_manifest(manifest_path)), env(ORT_LOGGING_LEVEL_WARNING,
                                                       "Overhauled.QNN.SparseSpMV") {
        std::error_code file_error;
        model_bytes = std::filesystem::file_size(model_path, file_error);
        if (file_error || model_bytes == 0 || model_bytes > kMaxModelBytes)
            throw std::runtime_error("QNN sparse SpMV model is missing or exceeds size limit");
        Ort::SessionOptions options;
        options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        options.SetIntraOpNumThreads(1);
        options.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        options.DisableMemPattern();
        const std::string library = provider_library.empty()
            ? "onnxruntime_providers_qnn.dll" : provider_library;
        env.RegisterExecutionProviderLibrary(
            kProvider, std::filesystem::path(library).native());
        provider_registered = true;
        auto devices = env.GetEpDevices();
        auto htp = find_htp_device(devices);
        const std::array<Ort::ConstEpDevice, 1> selected{htp};
        Ort::KeyValuePairs ep_options;
        options.AppendExecutionProvider_V2(env, selected, ep_options);
        options.AddConfigEntry("session.disable_cpu_ep_fallback", "1");
        session = std::make_unique<Ort::Session>(
            env, std::filesystem::path(model_path).c_str(), options);
        if (session->GetInputCount() != 1 || session->GetOutputCount() != 1)
            throw std::runtime_error("QNN CSR-SpMV graph must have exactly one input and output");
        auto input_info = session->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo();
        auto output_info = session->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo();
        if (input_info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT
            || output_info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT
            || input_info.GetShape() != std::vector<std::int64_t>{
                static_cast<std::int64_t>(manifest.columns)}
            || output_info.GetShape() != std::vector<std::int64_t>{
                static_cast<std::int64_t>(manifest.rows)})
            throw std::runtime_error("QNN CSR-SpMV graph tensor shapes do not match manifest");
    }
    ~Impl() {
        session.reset();
        if (provider_registered) {
            try { env.UnregisterExecutionProviderLibrary(kProvider); } catch (...) {}
        }
    }
    Manifest manifest;
    std::uintmax_t model_bytes = 0;
    Ort::Env env;
    std::unique_ptr<Ort::Session> session;
    std::mutex run_mutex;
    bool provider_registered = false;
};

QnnHtpSparseSpmvExecutor::QnnHtpSparseSpmvExecutor(
    const std::string& model_path, const std::string& manifest_path,
    const std::string& provider_library)
    : impl_(std::make_unique<Impl>(model_path, manifest_path, provider_library)) {}
QnnHtpSparseSpmvExecutor::~QnnHtpSparseSpmvExecutor() = default;

bool QnnHtpSparseSpmvExecutor::available() const noexcept {
    return impl_ && impl_->session != nullptr;
}

NpuSpmvStatus QnnHtpSparseSpmvExecutor::execute(
    CsrMatrixView matrix, const double* input, std::size_t input_size,
    double* output, std::size_t output_size, double max_relative_error,
    std::size_t max_workspace_bytes,
    const std::atomic_bool* cancellation) noexcept {
    try {
        if (!available()) return NpuSpmvStatus::unavailable;
        if (!input || !output || input_size != matrix.columns || output_size != matrix.rows
            || !std::isfinite(max_relative_error) || max_relative_error < 0.0
            || max_relative_error >= 1.0 || max_workspace_bytes == 0)
            return NpuSpmvStatus::invalid_argument;
        if (validate_csr(matrix, false) != Status::ok)
            return NpuSpmvStatus::invalid_structure;
        const auto& m = impl_->manifest;
        if (matrix.rows != m.rows || matrix.columns != m.columns
            || matrix.nonzeros != m.nonzeros
            || matrix_fingerprint(matrix) != m.fingerprint)
            return NpuSpmvStatus::invalid_structure;
        // The graph is QDQ-calibrated offline for a declared input envelope.
        // Never accept a caller tolerance tighter than the recorded validation.
        if (m.calibration_error > max_relative_error)
            return NpuSpmvStatus::numeric_error;
        if (matrix.columns > std::numeric_limits<std::size_t>::max() / sizeof(float)
            || matrix.rows > std::numeric_limits<std::size_t>::max() / sizeof(float)
            || matrix.rows > std::numeric_limits<std::size_t>::max() / sizeof(double)
            || m.padded_elements > std::numeric_limits<std::size_t>::max() / 8U)
            return NpuSpmvStatus::resource_limit;
        const std::size_t input_bytes = matrix.columns * sizeof(float);
        const std::size_t output_bytes = matrix.rows * sizeof(float);
        const std::size_t staged_output_bytes = matrix.rows * sizeof(double);
        const std::size_t padded_graph_bytes = m.padded_elements * 8U;
        if (impl_->model_bytes > std::numeric_limits<std::size_t>::max()
            || padded_graph_bytes > std::numeric_limits<std::size_t>::max()
                - static_cast<std::size_t>(impl_->model_bytes))
            return NpuSpmvStatus::resource_limit;
        const std::size_t graph_bytes = padded_graph_bytes
            + static_cast<std::size_t>(impl_->model_bytes);
        if (input_bytes > max_workspace_bytes)
            return NpuSpmvStatus::resource_limit;
        std::size_t workspace_bytes = input_bytes;
        if (output_bytes > max_workspace_bytes - workspace_bytes)
            return NpuSpmvStatus::resource_limit;
        workspace_bytes += output_bytes;
        if (staged_output_bytes > max_workspace_bytes - workspace_bytes)
            return NpuSpmvStatus::resource_limit;
        workspace_bytes += staged_output_bytes;
        if (graph_bytes > max_workspace_bytes - workspace_bytes)
            return NpuSpmvStatus::resource_limit;
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return NpuSpmvStatus::cancelled;

        std::vector<float> input_f32(input_size);
        for (std::size_t i = 0; i < input_size; ++i) {
            if (!std::isfinite(input[i])
                || std::abs(input[i]) > std::numeric_limits<float>::max())
                return NpuSpmvStatus::numeric_error;
            if (std::abs(input[i]) > m.max_abs_input)
                return NpuSpmvStatus::numeric_error;
            input_f32[i] = static_cast<float>(input[i]);
        }
        auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const std::int64_t shape[] = {static_cast<std::int64_t>(input_size)};
        auto tensor = Ort::Value::CreateTensor<float>(
            memory, input_f32.data(), input_f32.size(), shape, 1);
        Ort::AllocatorWithDefaultOptions allocator;
        const auto input_name = impl_->session->GetInputNameAllocated(0, allocator);
        const auto output_name = impl_->session->GetOutputNameAllocated(0, allocator);
        const char* input_names[] = {input_name.get()};
        const char* output_names[] = {output_name.get()};
        std::lock_guard<std::mutex> lock(impl_->run_mutex);
        auto results = impl_->session->Run(Ort::RunOptions{nullptr}, input_names,
                                            &tensor, 1, output_names, 1);
        if (cancellation && cancellation->load(std::memory_order_relaxed))
            return NpuSpmvStatus::cancelled;
        if (results.size() != 1) return NpuSpmvStatus::execution_error;
        const auto info = results.front().GetTensorTypeAndShapeInfo();
        if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT
            || info.GetElementCount() != output_size)
            return NpuSpmvStatus::execution_error;
        const float* data = results.front().GetTensorData<float>();
        std::vector<double> staged_output(output_size);
        for (std::size_t i = 0; i < output_size; ++i) {
            if (!std::isfinite(data[i])) return NpuSpmvStatus::numeric_error;
            staged_output[i] = static_cast<double>(data[i]);
        }
        std::copy(staged_output.begin(), staged_output.end(), output);
        return NpuSpmvStatus::ok;
    } catch (const std::bad_alloc&) {
        return NpuSpmvStatus::resource_limit;
    } catch (...) {
        return NpuSpmvStatus::execution_error;
    }
}

} // namespace nvlink::math_fabric::sparse
