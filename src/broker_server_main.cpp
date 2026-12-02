// SPDX-License-Identifier: MIT
// Copyright (c) 2024 NVLink Placement Contributors

#include "broker_server.h"
#ifdef OVERHAULED_HAS_QNN
#include "qnn_inference_executor.h"
#endif
#include "npu_device.h"
#ifdef OVERHAULED_HAS_ETHOSU_DRM
#include "ethosu_u85_drm_executor.h"
#endif

#include <csignal>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

std::weak_ptr<nvlink::broker::BrokerServer> g_server;

void signal_handler(int) {
    if (auto server = g_server.lock()) {
        server->stop();
    }
}

void print_usage(const char* argv0) {
    std::cout
        << "Usage: " << argv0 << " [port] [--bind-address IPV4] [--cpu-only] [--default-backend cpu|gpu|npu]\n"
        << "       [--gpu-offload-threshold BYTES] [--npu-enabled] [--npu-simulated]\n"
        << "       [--workers TOTAL] [--workers-control N] [--workers-realtime N]\n"
        << "       [--workers-throughput N] [--workers-exact-cpu N] [--workers-inference N]\n"
        << "       [--workers-elastic N] [--elastic-realtime-max N] [--elastic-throughput-max N]\n"
        << "       [--elastic-inference-max N] [--max-clients N] [--max-outstanding N] [--max-inflight-bytes N]\n"
        << "       [--npu-ethosu-bundle FILE] [--ethosu-device /dev/dri/renderD*]\n"
        << "       [--qnn-htp-model FILE] [--qnn-gpu-model FILE] [--qnn-provider FILE]\n"
        << "  --npu-ethosu-bundle: execute a Vela-compiled YU85BND1 model via mainline DRM.\n"
        << "  --qnn-htp-model: use a float32 ONNX model on Qualcomm Hexagon HTP/NPU.\n"
        << "  --qnn-gpu-model: use a float32 ONNX model on the integrated Qualcomm GPU.\n"
        << "  QNN execution requires an ONNX Runtime QNN package and a compatible fixed-shape model.\n"
        << "  --workers TOTAL: total broker worker budget (5..16384); reserved classes are allocated first.\n"
        << "  --workers-throughput N: explicitly size the dedicated throughput worker pool.\n"
        << "  --workers-elastic N: add at most 4096 topology-local elastic threads (default 0).\n"
        << "  Elastic workers serve RealtimeSpatial, Throughput and Inference only.\n"
        << "  --elastic-realtime-max N: maximum concurrent RealtimeSpatial elastic workers.\n"
        << "  --elastic-throughput-max N: maximum concurrent Throughput elastic workers.\n"
        << "  --elastic-inference-max N: maximum concurrent Inference elastic workers.\n"
        << "  Control and ExactCpu never borrow elastic workers.\n"
        << "  --workers-control/realtime/exact-cpu/inference N: dedicated class pool sizes.\n"
        << "  --bind-address IPV4: IPv4 listener address (use 127.0.0.1 behind an mTLS proxy).\n"
        << "  --require-mtls-proxy: require loopback bind so remote clients cannot reach the plaintext broker.\n"
        << "  --max-clients N: concurrent broker sessions (1..1024; one bounded I/O thread per session).\n"
        << "  --max-outstanding N: process-wide outstanding request cap (0 derives from client limits, max 65536).\n"
        << "  --max-inflight-bytes N: queued plus executing request and metadata memory budget (default 64 MiB).\n"
        << "  --npu-simulated: enable the CPU-emulated NPU executor for\n"
        << "    conformance/CI only. It is NOT hardware acceleration.\n"
        << "Starts broker interoperability server for YuKKi-OS task dispatch.\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--help") {
        print_usage(argv[0]);
        return 0;
    }

    nvlink::broker::BrokerServerConfig config;
    std::string ethosu_bundle;
    std::string ethosu_device;
    std::string qnn_htp_model;
    std::string qnn_gpu_model;
    std::string qnn_provider_library;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--bind-address" && i + 1 < argc) {
            config.bind_address = argv[++i];
            continue;
        }
        if (arg == "--require-mtls-proxy") {
            config.require_mtls_proxy = true;
            continue;
        }
        if (arg == "--cpu-only") {
            config.service_config.force_cpu_fallback = true;
            continue;
        }
        if (arg == "--default-backend" && i + 1 < argc) {
            const std::string value = argv[++i];
            if (value == "cpu") {
                config.service_config.default_backend = nvlink::broker::BackendKind::Cpu;
            } else if (value == "gpu") {
                config.service_config.default_backend = nvlink::broker::BackendKind::Gpu;
            } else if (value == "npu") {
                config.service_config.default_backend = nvlink::broker::BackendKind::Npu;
            } else {
                std::cerr << "Unknown backend: " << value << "\n";
                return 1;
            }
            continue;
        }
        if (arg == "--workers" && i + 1 < argc) {
            config.worker_threads = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--workers-control" && i + 1 < argc) {
            config.control_worker_threads = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--workers-realtime" && i + 1 < argc) {
            config.realtime_spatial_worker_threads = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--workers-throughput" && i + 1 < argc) {
            config.throughput_worker_threads = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--workers-exact-cpu" && i + 1 < argc) {
            config.exact_cpu_worker_threads = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--max-clients" && i + 1 < argc) {
            config.max_clients = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--max-outstanding" && i + 1 < argc) {
            config.max_outstanding_requests = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--max-inflight-bytes" && i + 1 < argc) {
            config.max_inflight_memory_bytes = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--workers-inference" && i + 1 < argc) {
            config.inference_worker_threads = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--workers-elastic" && i + 1 < argc) {
            config.elastic_worker_threads = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--elastic-realtime-max" && i + 1 < argc) {
            config.elastic_max_workers_per_class[static_cast<std::size_t>(
                nvlink::broker::WorkerClass::RealtimeSpatial)] = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--elastic-throughput-max" && i + 1 < argc) {
            config.elastic_max_workers_per_class[static_cast<std::size_t>(
                nvlink::broker::WorkerClass::Throughput)] = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--elastic-inference-max" && i + 1 < argc) {
            config.elastic_max_workers_per_class[static_cast<std::size_t>(
                nvlink::broker::WorkerClass::Inference)] = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--gpu-offload-threshold" && i + 1 < argc) {
            config.service_config.gpu_offload_threshold_bytes = std::stoull(argv[++i]);
            continue;
        }
        if (arg == "--npu-enabled") {
            config.service_config.npu_enabled = true;
            continue;
        }
        if (arg == "--npu-ethosu-bundle" && i + 1 < argc) {
            ethosu_bundle = argv[++i];
            continue;
        }
        if (arg == "--ethosu-device" && i + 1 < argc) {
            ethosu_device = argv[++i];
            continue;
        }
        if (arg == "--qnn-htp-model" && i + 1 < argc) {
            qnn_htp_model = argv[++i];
            continue;
        }
        if (arg == "--qnn-gpu-model" && i + 1 < argc) {
            qnn_gpu_model = argv[++i];
            continue;
        }
        if (arg == "--qnn-provider" && i + 1 < argc) {
            qnn_provider_library = argv[++i];
            continue;
        }
        if (arg == "--npu-simulated") {
            config.service_config.npu_enabled = true;
            config.service_config.npu_executor =
                std::make_shared<nvlink::broker::SimulatedNpuExecutor>();
            continue;
        }
        config.port = std::stoi(arg);
    }

    if (!ethosu_device.empty() && ethosu_bundle.empty()) {
        std::cerr << "--ethosu-device requires --npu-ethosu-bundle FILE\n";
        return 1;
    }
    if (!ethosu_bundle.empty()) {
#ifdef OVERHAULED_HAS_ETHOSU_DRM
        auto executor = std::make_shared<nvlink::broker::EthosU85DrmExecutor>(
            ethosu_bundle, ethosu_device);
        if (!executor->available()) {
            std::cerr << "Ethos-U mainline DRM device unavailable: "
                      << executor->device_path() << "\n";
            return 1;
        }
        config.service_config.npu_enabled = true;
        config.service_config.npu_executor = std::move(executor);
#else
        std::cerr << "Ethos-U DRM support is not compiled in; rebuild with "
                     "-DENABLE_ETHOSU_DRM=ON\n";
        return 1;
#endif
    }

    if (!qnn_htp_model.empty() || !qnn_gpu_model.empty()) {
#ifdef OVERHAULED_HAS_QNN
        if (!qnn_htp_model.empty() &&
            (!ethosu_bundle.empty() || config.service_config.npu_executor != nullptr)) {
            std::cerr << "Choose one NPU implementation: Ethos-U DRM or Qualcomm QNN HTP.\n";
            return 1;
        }
        if (!qnn_htp_model.empty()) {
            config.service_config.qnn_npu_cpu_executor =
                std::make_shared<nvlink::broker::QnnInferenceExecutor>(
                    qnn_htp_model, nvlink::broker::QnnTarget::Cpu);
            try {
                config.service_config.npu_executor =
                    std::make_shared<nvlink::broker::QnnInferenceExecutor>(
                        qnn_htp_model, nvlink::broker::QnnTarget::Htp, qnn_provider_library);
                config.service_config.npu_enabled = true;
                std::cout << "Qualcomm QNN Hexagon HTP/NPU inference enabled.\n";
            } catch (const std::exception& ex) {
                std::cerr << "Qualcomm QNN HTP unavailable; matching CPU model remains enabled: "
                          << ex.what() << "\n";
            }
        }
        if (!qnn_gpu_model.empty()) {
            config.service_config.qnn_gpu_cpu_executor =
                std::make_shared<nvlink::broker::QnnInferenceExecutor>(
                    qnn_gpu_model, nvlink::broker::QnnTarget::Cpu);
            try {
                config.service_config.qnn_gpu_executor =
                    std::make_shared<nvlink::broker::QnnInferenceExecutor>(
                        qnn_gpu_model, nvlink::broker::QnnTarget::Gpu, qnn_provider_library);
                std::cout << "Qualcomm QNN Adreno GPU inference enabled.\n";
            } catch (const std::exception& ex) {
                std::cerr << "Qualcomm QNN GPU unavailable; matching CPU model remains enabled: "
                          << ex.what() << "\n";
            }
        }
#else
        std::cerr << "QNN support is not compiled in; rebuild with -DENABLE_QNN=ON and set ONNXRUNTIME_QNN_ROOT.\n";
        return 1;
#endif
    } else if (!qnn_provider_library.empty()) {
        std::cerr << "--qnn-provider requires --qnn-htp-model or --qnn-gpu-model.\n";
        return 1;
    }

    try {
        auto server = std::make_shared<nvlink::broker::BrokerServer>(config);
        g_server = server;
        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);

        std::cout << "Starting broker server on port " << config.port
                  << (config.service_config.force_cpu_fallback ? " (cpu-only mode)" : "")
                  << "\n";
        server->run();
        std::cout << "Broker server stopped cleanly.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Broker server failed: " << ex.what() << "\n";
        return 1;
    }
}
