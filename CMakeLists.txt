# SPDX-License-Identifier: MIT
# Copyright (c) 2024 NVLink Placement Contributors

cmake_minimum_required(VERSION 3.18)
project(OverhauledTensorRuntime VERSION 1.22.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ENABLE_CUDA "Enable CUDA acceleration when a CUDA compiler/toolkit is available" ON)
option(ENABLE_SYCL "Enable the optional DPC++/SYCL Math Fabric backend" OFF)
option(ENABLE_NVENC "Enable the optional NVIDIA NVENC media encoder backend" OFF)
set(NV_CODEC_SDK_ROOT "" CACHE PATH "NVIDIA Video Codec SDK root (contains Interface/nvEncodeAPI.h)")
option(ENABLE_NVLINK_HARDWARE_TESTS "Build opt-in tests that require real CUDA GPUs connected by NVLink" OFF)
option(ENABLE_NUMA_HARDWARE_TESTS "Build strict tests that require Linux NUMA policy and page-residency verification" OFF)
option(ENABLE_TENSORRT "Enable TensorRT runtime server" OFF)
option(BUILD_BROKER "Build broker interoperability service and server" ON)
option(ENABLE_RUST_CORE_PARITY "Build experimental Rust/C++ parity tests (Linux)" OFF)
option(ENABLE_RUST_BROKER_DECODER "Use experimental Rust BRK request decoding (Linux)" OFF)
option(ENABLE_RUST_PORTABLE_RUNTIME "Use experimental Rust portable broker and numerical components (Linux)" OFF)
option(BUILD_EXAMPLES "Build example binaries" ON)
option(BUILD_BENCHMARKS "Build opt-in Math Fabric CPU microbenchmarks" OFF)
option(ENABLE_NUMERICAL_SPMV_HTTP "Build the opt-in TLS 1.3 numerical SpMV reference worker" OFF)
option(ENABLE_INTEROP_ENCRYPTION "Enable interop encryption layer" OFF)
option(ENABLE_ETHOSU_DRM "Enable the mainline Linux Ethos-U DRM executor" OFF)
option(ENABLE_QNN "Enable Qualcomm ONNX Runtime QNN execution on Windows ARM64" OFF)
set(ONNXRUNTIME_QNN_ROOT "" CACHE PATH "Extracted Qualcomm.ML.OnnxRuntime.QNN package root")
option(ENABLE_WASM_RUNTIME "Enable native Wasmtime compilation and runtime composition" OFF)
option(ENABLE_WASMEDGE_RUNTIME "Enable the optional WasmEdge core-Wasm adapter" OFF)
option(ENABLE_WASM_HANDOFF "Enable authenticated WASM artifact handoff receiver primitives" OFF)
option(ENABLE_WASM_HANDOFF_HTTP "Enable the TLS 1.3 mTLS HTTP handoff ingress (requires ENABLE_WASM_HANDOFF)" OFF)
option(ENABLE_CRAWL_FRONTIER_HTTP "Build the TLS 1.3 mTLS distributed crawler frontier service" OFF)
set(WASMTIME_ROOT "" CACHE PATH "Root of a Wasmtime C API installation")
set(WASMEDGE_ROOT "" CACHE PATH "Root of a WasmEdge C API installation")

if(ENABLE_ETHOSU_DRM AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "ENABLE_ETHOSU_DRM is supported only on Linux.")
endif()

if(ENABLE_QNN)
    if(NOT WIN32 OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        message(FATAL_ERROR "ENABLE_QNN is currently supported only for Windows ARM64 builds.")
    endif()
    find_path(ONNXRUNTIME_QNN_INCLUDE_DIR onnxruntime_cxx_api.h
        HINTS "${ONNXRUNTIME_QNN_ROOT}/build/native/include"
              "${ONNXRUNTIME_QNN_ROOT}/include" REQUIRED)
    find_library(ONNXRUNTIME_QNN_LIBRARY NAMES onnxruntime
        HINTS "${ONNXRUNTIME_QNN_ROOT}/build/native/lib/arm64"
              "${ONNXRUNTIME_QNN_ROOT}/lib/arm64" REQUIRED)
    find_file(ONNXRUNTIME_QNN_PROVIDER_DLL onnxruntime_providers_qnn.dll
        HINTS "${ONNXRUNTIME_QNN_ROOT}/runtimes/win-arm64/native"
              "${ONNXRUNTIME_QNN_ROOT}/build/native/lib/arm64" REQUIRED)
    get_filename_component(ONNXRUNTIME_QNN_RUNTIME_DIR
        "${ONNXRUNTIME_QNN_PROVIDER_DLL}" DIRECTORY)
endif()

include(CheckLanguage)
include(CTest)
find_package(Threads REQUIRED)

if(ENABLE_RUST_CORE_PARITY OR ENABLE_RUST_BROKER_DECODER OR ENABLE_RUST_PORTABLE_RUNTIME)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT BUILD_BROKER OR CMAKE_CROSSCOMPILING)
        message(FATAL_ERROR "Experimental Rust integration requires a native Linux broker build.")
    endif()
    if(BUILD_SHARED_LIBS)
        message(FATAL_ERROR "Experimental Rust integration currently requires static C++ libraries.")
    endif()
    find_program(OVERHAULED_CARGO cargo REQUIRED)
    set(OVERHAULED_RUST_TARGET_DIR "${CMAKE_CURRENT_BINARY_DIR}/cargo")
    set(OVERHAULED_RUST_ARCHIVE "${OVERHAULED_RUST_TARGET_DIR}/release/liboverhauled_core.a")
    file(GLOB_RECURSE OVERHAULED_RUST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/rust/src/*.rs")
    add_custom_command(OUTPUT "${OVERHAULED_RUST_ARCHIVE}"
        COMMAND "${OVERHAULED_CARGO}" build --release --locked --manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/rust/Cargo.toml"
            --target-dir "${OVERHAULED_RUST_TARGET_DIR}"
        DEPENDS ${OVERHAULED_RUST_SOURCES} rust/Cargo.toml rust/Cargo.lock
        VERBATIM)
    add_custom_target(overhauled_rust_build DEPENDS "${OVERHAULED_RUST_ARCHIVE}")
    add_library(Overhauled::rust_core STATIC IMPORTED GLOBAL)
    set_target_properties(Overhauled::rust_core PROPERTIES IMPORTED_LOCATION "${OVERHAULED_RUST_ARCHIVE}")
    add_dependencies(Overhauled::rust_core overhauled_rust_build)
    if(ENABLE_RUST_BROKER_DECODER OR ENABLE_RUST_PORTABLE_RUNTIME)
        install(FILES "${OVERHAULED_RUST_ARCHIVE}" DESTINATION ${CMAKE_INSTALL_LIBDIR})
    endif()
endif()

function(overhauled_enable_rust_portable target)
    target_compile_definitions(${target} PRIVATE OVERHAULED_RUST_PORTABLE_RUNTIME=1)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/rust/include")
    target_link_libraries(${target} PRIVATE Overhauled::rust_core Threads::Threads ${CMAKE_DL_LIBS} m)
endfunction()

if(ENABLE_CRAWL_FRONTIER_HTTP)
    find_package(OpenSSL 1.1.1 REQUIRED COMPONENTS SSL)
    find_package(Boost 1.75 REQUIRED COMPONENTS json)
    add_library(crawl_frontier src/crawl_frontier.cpp)
    add_library(Overhauled::crawl_frontier ALIAS crawl_frontier)
    target_include_directories(crawl_frontier PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(crawl_frontier PUBLIC Boost::json OpenSSL::SSL Threads::Threads)
    if(WIN32)
        target_compile_definitions(crawl_frontier PRIVATE _WIN32_WINNT=0x0602 WINVER=0x0602)
        target_link_libraries(crawl_frontier PUBLIC ws2_32)
    endif()
    add_executable(crawl_frontierd src/crawl_frontierd.cpp)
    target_link_libraries(crawl_frontierd PRIVATE crawl_frontier)
    install(TARGETS crawl_frontierd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(BUILD_TESTING)
        add_executable(crawl_frontier_test tests/crawl_frontier_test.cpp)
        target_link_libraries(crawl_frontier_test PRIVATE crawl_frontier Threads::Threads)
        add_test(NAME crawl_frontier_test COMMAND crawl_frontier_test)
        set_tests_properties(crawl_frontier_test PROPERTIES TIMEOUT 15)
    endif()
endif()

# Shared, advisory telemetry adapter for YuKKi-OS Chaos scheduling.
add_library(chaos_runtime_observation_adapter src/chaos_runtime_observation_adapter.cpp)
add_library(Overhauled::chaos_runtime_observation_adapter ALIAS chaos_runtime_observation_adapter)
target_include_directories(chaos_runtime_observation_adapter PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

add_library(crawler_metrics src/crawler_metrics.cpp)
add_library(Overhauled::crawler_metrics ALIAS crawler_metrics)

add_library(multivariate_stats src/multivariate_stats.cpp)
add_library(Overhauled::multivariate_stats ALIAS multivariate_stats)

# Standards-based RTP/RTCP packet codec plus the bounded YKRF/1 YKMC fragment envelope.
add_library(media_transport src/rtp_transport.cpp)
add_library(Overhauled::media_transport ALIAS media_transport)
target_include_directories(media_transport PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

# Codec backend selection is independent of RTP framing and has no vendor SDK dependency.
add_library(media_codec_adapter src/media_codec_adapter.cpp)
add_library(Overhauled::media_codec_adapter ALIAS media_codec_adapter)
target_include_directories(media_codec_adapter PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

if(ENABLE_NVENC)
    if(NOT ENABLE_CUDA)
        message(FATAL_ERROR "ENABLE_NVENC=ON requires ENABLE_CUDA=ON.")
    endif()
    # Resolve the SDK only after CUDA discovery; the default build stays vendor-free.
endif()

# Math Fabric is an in-process, CPU-first computational library. It reuses the
# established stream-statistics component and does not add a broker or scheduler.
add_library(math_fabric src/math_fabric.cpp src/sparse_eigen.cpp src/sparse_lanczos.cpp src/sparse_lanczos_npu.cpp src/sparse_lanczos_npu_solver.cpp src/sparse_eigen_cuda_stub.cpp src/sparse_lanczos_cuda_stub.cpp src/sparse_lanczos_multi_cuda_stub.cpp src/sparse_lanczos_multi_spmv_stub.cpp src/sparse_lanczos_partition.cpp src/sparse_lanczos_multi.cpp src/sparse_fabric.cpp)
add_library(Overhauled::math_fabric ALIAS math_fabric)
target_include_directories(math_fabric PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(math_fabric PUBLIC multivariate_stats)
if(ENABLE_RUST_PORTABLE_RUNTIME)
    overhauled_enable_rust_portable(math_fabric)
    overhauled_enable_rust_portable(multivariate_stats)
    overhauled_enable_rust_portable(media_transport)
endif()

if(ENABLE_NUMERICAL_SPMV_HTTP)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "ENABLE_NUMERICAL_SPMV_HTTP currently requires Linux.")
    endif()
    find_package(OpenSSL 1.1.1 REQUIRED COMPONENTS SSL Crypto)
    find_package(Boost 1.75 REQUIRED)
    # This internal codec is linked into each final executable. Keeping it
    # as an object library avoids an intermediate CUDA device-link over a
    # host-only static archive; math_fabric's relocatable device symbols are
    # resolved together at the executable link, as in the sparse CUDA tests.
    add_library(numerical_spmv_wire OBJECT src/numerical_spmv_wire.cpp)
    target_include_directories(numerical_spmv_wire PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(numerical_spmv_wire PUBLIC Overhauled::math_fabric OpenSSL::Crypto)
    add_executable(numerical_spmv_httpd src/numerical_spmv_httpd.cpp)
    target_link_libraries(numerical_spmv_httpd PRIVATE numerical_spmv_wire Boost::boost OpenSSL::SSL Threads::Threads)
    if(BUILD_TESTING)
        add_executable(numerical_spmv_wire_test tests/numerical_spmv_wire_test.cpp)
        target_link_libraries(numerical_spmv_wire_test PRIVATE numerical_spmv_wire)
        add_test(NAME numerical_spmv_wire_test COMMAND numerical_spmv_wire_test)
        set_tests_properties(numerical_spmv_wire_test PROPERTIES TIMEOUT 15)
    endif()
endif()

if(ENABLE_SYCL)
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-fsycl" HAS_DPCPP_SYCL_FLAG)
    if(NOT HAS_DPCPP_SYCL_FLAG)
        message(FATAL_ERROR
            "ENABLE_SYCL=ON requires a C++ compiler and linker supporting -fsycl (for example Intel oneAPI DPC++).")
    endif()
    target_sources(math_fabric PRIVATE src/sycl_backend.cpp)
    target_compile_options(math_fabric PRIVATE -fsycl)
    target_link_options(math_fabric PUBLIC -fsycl)
    target_compile_definitions(math_fabric PUBLIC OVERHAULED_HAS_SYCL=1)
    message(STATUS "Optional DPC++/SYCL Math Fabric backend enabled")
else()
    message(STATUS "SYCL support disabled; CPU/CUDA/NPU backend configuration is unchanged")
endif()

if(ENABLE_QNN)
    target_sources(math_fabric PRIVATE src/qnn_sparse_spmv_executor.cpp)
    target_include_directories(math_fabric PRIVATE ${ONNXRUNTIME_QNN_INCLUDE_DIR})
    target_link_libraries(math_fabric PUBLIC ${ONNXRUNTIME_QNN_LIBRARY})
    target_compile_definitions(math_fabric PUBLIC OVERHAULED_HAS_QNN_SPARSE_SPMV=1)
endif()

add_library(crawl_fabric src/crawl_fabric.cpp)
add_library(Overhauled::crawl_fabric ALIAS crawl_fabric)
target_include_directories(crawl_fabric PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(crawl_fabric PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(crawl_fabric PUBLIC bcrypt)
endif()
target_include_directories(multivariate_stats PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_include_directories(crawler_metrics PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

if(BUILD_TESTING)
    add_executable(chaos_runtime_observation_adapter_test tests/chaos_runtime_observation_adapter_test.cpp)
    target_link_libraries(chaos_runtime_observation_adapter_test PRIVATE
        Overhauled::chaos_runtime_observation_adapter)
    add_test(NAME chaos_runtime_observation_adapter_test
        COMMAND chaos_runtime_observation_adapter_test)

    add_executable(crawler_metrics_test tests/crawler_metrics_test.cpp)
    target_link_libraries(crawler_metrics_test PRIVATE crawler_metrics)
    add_test(NAME crawler_metrics_test COMMAND crawler_metrics_test)

    add_executable(crawl_fabric_test tests/crawl_fabric_test.cpp)
    target_link_libraries(crawl_fabric_test PRIVATE crawl_fabric)
    add_test(NAME crawl_fabric_test COMMAND crawl_fabric_test)

    add_executable(math_fabric_test tests/math_fabric_test.cpp)
    target_link_libraries(math_fabric_test PRIVATE Overhauled::math_fabric)
    add_test(NAME math_fabric_test COMMAND math_fabric_test)

    if(ENABLE_SYCL)
        add_executable(sycl_backend_test tests/sycl_backend_test.cpp)
        target_link_libraries(sycl_backend_test PRIVATE Overhauled::math_fabric)
        add_test(NAME sycl_backend_test COMMAND sycl_backend_test)
        set_tests_properties(sycl_backend_test PROPERTIES
            SKIP_RETURN_CODE 77
            LABELS "sycl;accelerator"
            TIMEOUT 30)
    endif()

    add_executable(sparse_eigen_test tests/sparse_eigen_test.cpp)
    target_link_libraries(sparse_eigen_test PRIVATE Overhauled::math_fabric)
    add_test(NAME sparse_eigen_test COMMAND sparse_eigen_test)

    add_executable(sparse_lanczos_test tests/sparse_lanczos_test.cpp)
    target_link_libraries(sparse_lanczos_test PRIVATE Overhauled::math_fabric)
    add_test(NAME sparse_lanczos_test COMMAND sparse_lanczos_test)

    add_executable(sparse_lanczos_npu_test tests/sparse_lanczos_npu_test.cpp)
    target_link_libraries(sparse_lanczos_npu_test PRIVATE Overhauled::math_fabric)
    add_test(NAME sparse_lanczos_npu_test COMMAND sparse_lanczos_npu_test)

    add_executable(sparse_lanczos_npu_solver_test tests/sparse_lanczos_npu_solver_test.cpp)
    target_link_libraries(sparse_lanczos_npu_solver_test PRIVATE Overhauled::math_fabric)
    add_test(NAME sparse_lanczos_npu_solver_test COMMAND sparse_lanczos_npu_solver_test)
    set_tests_properties(sparse_lanczos_npu_solver_test PROPERTIES TIMEOUT 15)
 
    add_executable(sparse_lanczos_multi_stub_test tests/sparse_lanczos_multi_stub_test.cpp)
    target_link_libraries(sparse_lanczos_multi_stub_test PRIVATE Overhauled::math_fabric)
    add_test(NAME sparse_lanczos_multi_stub_test COMMAND sparse_lanczos_multi_stub_test)

    add_executable(sparse_lanczos_multi_lanczos_stub_test tests/sparse_lanczos_multi_lanczos_stub_test.cpp)
    target_link_libraries(sparse_lanczos_multi_lanczos_stub_test PRIVATE Overhauled::math_fabric)

    add_executable(sparse_lanczos_partition_test tests/sparse_lanczos_partition_test.cpp)
    target_link_libraries(sparse_lanczos_partition_test PRIVATE Overhauled::math_fabric)
    add_test(NAME sparse_lanczos_partition_test COMMAND sparse_lanczos_partition_test)

    add_executable(sparse_fabric_test tests/sparse_fabric_test.cpp)
    target_link_libraries(sparse_fabric_test PRIVATE Overhauled::math_fabric)
    add_test(NAME sparse_fabric_test COMMAND sparse_fabric_test)

    add_executable(rtp_transport_test tests/rtp_transport_test.cpp)
    target_link_libraries(rtp_transport_test PRIVATE Overhauled::media_transport)
    add_test(NAME rtp_transport_test COMMAND rtp_transport_test)

    add_executable(media_codec_adapter_test tests/media_codec_adapter_test.cpp)
    target_link_libraries(media_codec_adapter_test PRIVATE Overhauled::media_codec_adapter)
    add_test(NAME media_codec_adapter_test COMMAND media_codec_adapter_test)
endif()

# Standalone diagnostic benchmark; off by default and never linked into runtime targets.
if(BUILD_BENCHMARKS)
    add_executable(math_fabric_benchmark benchmarks/math_fabric_benchmark.cpp)
    target_link_libraries(math_fabric_benchmark PRIVATE Overhauled::math_fabric)

    # Diagnostic only: compares the CPU reference with the optional CUDA
    # backend, including allocation and transfer costs. Never linked at runtime.
    add_executable(sparse_lanczos_benchmark benchmarks/sparse_lanczos_benchmark.cpp)
    target_link_libraries(sparse_lanczos_benchmark PRIVATE Overhauled::math_fabric)

    # Cross-repository CPU solver stage for YuKKi-OS Chaos Crawler CI.
    add_executable(yukki_chaos_crawler_solver_benchmark
        benchmarks/yukki_chaos_crawler_solver_benchmark.cpp)
    target_link_libraries(yukki_chaos_crawler_solver_benchmark PRIVATE
        Overhauled::math_fabric)

    # End-to-end CPU/serialized/concurrent multi-GPU CSR SpMV comparison.
    add_executable(sparse_multi_gpu_spmv_benchmark
        benchmarks/sparse_multi_gpu_spmv_benchmark.cpp)
    target_link_libraries(sparse_multi_gpu_spmv_benchmark PRIVATE
        Overhauled::math_fabric)
endif()

set(HAS_CUDA OFF)
set(HAS_CUBLAS OFF)
if(ENABLE_CUDA)
    check_language(CUDA)
    if(CMAKE_CUDA_COMPILER)
        enable_language(CUDA)
        set(CMAKE_CUDA_STANDARD 17)
        set(CMAKE_CUDA_STANDARD_REQUIRED ON)
        find_package(CUDAToolkit QUIET)
        if(CUDAToolkit_FOUND)
            set(HAS_CUDA ON)
            if(TARGET CUDA::cublas)
                set(HAS_CUBLAS ON)
            endif()
            message(STATUS "CUDA enabled with toolkit ${CUDAToolkit_VERSION}")
        else()
            message(WARNING "CUDA compiler found but CUDAToolkit not found; building CPU-only.")
        endif()
    else()
        message(STATUS "CUDA compiler not found; building CPU-only.")
    endif()
else()
    message(STATUS "CUDA support disabled by ENABLE_CUDA=OFF.")
endif()

if(HAS_CUDA)
    target_sources(math_fabric PRIVATE src/sparse_eigen_cuda.cu src/sparse_lanczos_cuda.cu src/sparse_lanczos_multi_cuda.cu src/sparse_lanczos_multi_spmv.cu)
    target_compile_definitions(math_fabric PUBLIC NVLINK_SPARSE_HAS_CUDA=1)
    target_link_libraries(math_fabric PUBLIC CUDA::cudart)
    set_target_properties(math_fabric PROPERTIES CUDA_SEPARABLE_COMPILATION ON)
    if(BUILD_TESTING)
        add_executable(sparse_eigen_cuda_test tests/sparse_eigen_cuda_test.cpp)
        target_link_libraries(sparse_eigen_cuda_test PRIVATE Overhauled::math_fabric)
        add_test(NAME sparse_eigen_cuda_test COMMAND sparse_eigen_cuda_test)
        set_tests_properties(sparse_eigen_cuda_test PROPERTIES
            SKIP_RETURN_CODE 77
            LABELS "cuda;sparse")
        add_executable(sparse_lanczos_cuda_test tests/sparse_lanczos_cuda_test.cpp)
        target_link_libraries(sparse_lanczos_cuda_test PRIVATE Overhauled::math_fabric)
        add_test(NAME sparse_lanczos_cuda_test COMMAND sparse_lanczos_cuda_test)
        set_tests_properties(sparse_lanczos_cuda_test PROPERTIES
            SKIP_RETURN_CODE 77
            LABELS "cuda;sparse")
        add_executable(sparse_lanczos_multi_cuda_test tests/sparse_lanczos_multi_cuda_test.cpp)
        target_link_libraries(sparse_lanczos_multi_cuda_test PRIVATE Overhauled::math_fabric)
        add_test(NAME sparse_lanczos_multi_cuda_test COMMAND sparse_lanczos_multi_cuda_test)
        set_tests_properties(sparse_lanczos_multi_cuda_test PROPERTIES
            SKIP_RETURN_CODE 77
            LABELS "cuda;sparse;multi-gpu")
        add_executable(sparse_lanczos_multi_lanczos_cuda_test tests/sparse_lanczos_multi_lanczos_cuda_test.cpp)
        target_link_libraries(sparse_lanczos_multi_lanczos_cuda_test PRIVATE Overhauled::math_fabric)
        add_test(NAME sparse_lanczos_multi_lanczos_cuda_test COMMAND sparse_lanczos_multi_lanczos_cuda_test)
        set_tests_properties(sparse_lanczos_multi_lanczos_cuda_test PROPERTIES
            SKIP_RETURN_CODE 77
            LABELS "cuda;sparse;multi-gpu")
        add_executable(sparse_lanczos_multi_spmv_cuda_test tests/sparse_lanczos_multi_spmv_cuda_test.cpp)
        target_link_libraries(sparse_lanczos_multi_spmv_cuda_test PRIVATE Overhauled::math_fabric)
        add_test(NAME sparse_lanczos_multi_spmv_cuda_test COMMAND sparse_lanczos_multi_spmv_cuda_test)
        set_tests_properties(sparse_lanczos_multi_spmv_cuda_test PROPERTIES
            SKIP_RETURN_CODE 77
            LABELS "cuda;sparse;multi-gpu")
    endif()
endif()

if(NOT HAS_CUDA AND BUILD_TESTING)
    # This verifies the CPU-only stub. In CUDA builds the same API resolves to
    # the real solver and must be exercised by the CUDA hardware test instead.
    add_test(NAME sparse_lanczos_multi_lanczos_stub_test
        COMMAND sparse_lanczos_multi_lanczos_stub_test)
endif()

if(ENABLE_NVENC)
    if(NOT HAS_CUDA)
        message(FATAL_ERROR "ENABLE_NVENC=ON requires a discovered CUDA compiler and toolkit.")
    endif()
    find_path(NVENC_INCLUDE_DIR nvEncodeAPI.h
        HINTS "${NV_CODEC_SDK_ROOT}/Interface" "${NV_CODEC_SDK_ROOT}/include"
        ENV NV_CODEC_SDK_ROOT PATH_SUFFIXES Interface include REQUIRED)
    find_library(NVENC_LIBRARY NAMES nvidia-encode nvencodeapi nvencodeapi64
        HINTS "${NV_CODEC_SDK_ROOT}/Lib/linux/stubs/x86_64" "${NV_CODEC_SDK_ROOT}/Lib/linux/x86_64" "${NV_CODEC_SDK_ROOT}/Lib/Windows/x64"
        REQUIRED)
    target_sources(media_codec_adapter PRIVATE src/nvenc_backend.cpp)
    target_include_directories(media_codec_adapter PRIVATE "${NVENC_INCLUDE_DIR}")
    target_compile_definitions(media_codec_adapter PUBLIC OVERHAULED_HAS_NVENC=1)
    target_link_libraries(media_codec_adapter PRIVATE CUDA::cuda_driver "${NVENC_LIBRARY}")
endif()

set(HAS_TENSORRT OFF)
if(ENABLE_TENSORRT)
    if(NOT HAS_CUDA)
        message(FATAL_ERROR "ENABLE_TENSORRT=ON requires CUDA support.")
    endif()

    set(TENSORRT_ROOT /usr/local/tensorrt CACHE PATH "Path to TensorRT root")
    find_path(TENSORRT_INCLUDE_DIR NvInfer.h
        HINTS ${TENSORRT_ROOT}/include /usr/include /usr/local/cuda/include)
    find_library(NVINFER_LIB nvinfer
        HINTS ${TENSORRT_ROOT}/lib /usr/lib/x86_64-linux-gnu /usr/local/cuda/lib64)
    find_library(NVONNXPARSER_LIB nvonnxparser
        HINTS ${TENSORRT_ROOT}/lib /usr/lib/x86_64-linux-gnu /usr/local/cuda/lib64)

    if(NOT TENSORRT_INCLUDE_DIR OR NOT NVINFER_LIB OR NOT NVONNXPARSER_LIB)
        message(FATAL_ERROR "TensorRT requested but not found. Set ENABLE_TENSORRT=OFF or provide TENSORRT_ROOT.")
    endif()

    set(HAS_TENSORRT ON)
    message(STATUS "TensorRT enabled from ${TENSORRT_ROOT}")
else()
    message(STATUS "TensorRT support disabled by default. Set ENABLE_TENSORRT=ON to build gpu_runtime_server.")
endif()

add_library(nvlink_placement src/nvlink_placement.cpp)
add_library(Overhauled::nvlink_placement ALIAS nvlink_placement)
target_include_directories(nvlink_placement PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(nvlink_placement PUBLIC Threads::Threads)
if(HAS_CUDA)
    target_compile_definitions(nvlink_placement PUBLIC NVLINK_PLACEMENT_HAS_CUDA=1)
    target_link_libraries(nvlink_placement PUBLIC CUDA::cudart)
endif()

add_library(adi_server src/adi_server.cpp)
add_library(Overhauled::adi_server ALIAS adi_server)
target_include_directories(adi_server PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(adi_server PUBLIC nvlink_placement Threads::Threads)
if(HAS_CUBLAS)
    target_compile_definitions(adi_server PUBLIC NVLINK_ADI_HAS_CUBLAS=1)
    target_link_libraries(adi_server PUBLIC CUDA::cublas)
endif()

set(OVERHAULED_INSTALL_TARGETS chaos_runtime_observation_adapter crawler_metrics multivariate_stats math_fabric media_transport media_codec_adapter crawl_fabric nvlink_placement adi_server)
if(ENABLE_CRAWL_FRONTIER_HTTP)
    list(APPEND OVERHAULED_INSTALL_TARGETS crawl_frontier)
endif()
if(BUILD_BROKER)
    add_library(broker_service
        src/broker_protocol.cpp src/brk2_protocol.cpp src/broker_service.cpp
        src/numa_payload_arena.cpp src/broker_server.cpp src/worker_topology.cpp src/worker_scheduler.cpp src/geospatial_frame.cpp src/media_stream.cpp
        src/wasm_sandbox.cpp src/crawl_worker_dispatch.cpp)
    add_library(Overhauled::broker_service ALIAS broker_service)
    target_include_directories(broker_service PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(broker_service PUBLIC adi_server nvlink_placement crawl_fabric Threads::Threads)
    if(ENABLE_RUST_BROKER_DECODER)
        target_compile_definitions(broker_service PRIVATE OVERHAULED_RUST_BROKER_DECODER=1)
        target_include_directories(broker_service PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/rust/include")
        target_link_libraries(broker_service PRIVATE Overhauled::rust_core ${CMAKE_DL_LIBS} m)
    endif()
    if(ENABLE_RUST_PORTABLE_RUNTIME)
        overhauled_enable_rust_portable(broker_service)
    endif()
    if(ENABLE_CRAWL_FABRIC_HTTP)
        find_package(Boost 1.75 REQUIRED COMPONENTS json)
        find_package(OpenSSL 1.1.1 REQUIRED COMPONENTS SSL)
        target_sources(broker_service PRIVATE src/crawl_fabric_http_server.cpp)
        target_link_libraries(broker_service PUBLIC Boost::json OpenSSL::SSL)
        target_compile_definitions(broker_service PUBLIC OVERHAULED_HAS_CRAWL_FABRIC_HTTP=1)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_executable(crawl_frontier_httpd src/crawl_frontier_httpd.cpp)
            target_link_libraries(crawl_frontier_httpd PRIVATE broker_service Boost::json OpenSSL::SSL)
            list(APPEND OVERHAULED_INSTALL_TARGETS crawl_frontier_httpd)
        endif()
    endif()
    if(WIN32)
        target_compile_definitions(broker_service PRIVATE
            _WIN32_WINNT=0x0602 WINVER=0x0602 PSAPI_VERSION=1)
        target_link_libraries(broker_service PUBLIC Psapi ws2_32)
    endif()

    if(ENABLE_WASM_HANDOFF)
        find_package(OpenSSL 1.1.1 REQUIRED COMPONENTS Crypto)
        if(ENABLE_WASM_HANDOFF_HTTP)
            find_package(Boost 1.75 REQUIRED COMPONENTS json)
            find_package(OpenSSL 1.1.1 REQUIRED COMPONENTS SSL)
            target_sources(broker_service PRIVATE src/wasm_handoff_http_server.cpp)
            target_link_libraries(broker_service PUBLIC Boost::json OpenSSL::SSL)
            target_compile_definitions(broker_service PUBLIC OVERHAULED_HAS_WASM_HANDOFF_HTTP=1)
        endif()
        target_sources(broker_service PRIVATE
            src/wasm_handoff_receiver.cpp
            src/wasm_handoff_executor.cpp)
        target_link_libraries(broker_service PUBLIC OpenSSL::Crypto)
        target_compile_definitions(broker_service PUBLIC OVERHAULED_HAS_WASM_HANDOFF=1)
    endif()
    list(APPEND OVERHAULED_INSTALL_TARGETS broker_service)

    if(ENABLE_INTEROP_ENCRYPTION)
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/interop_encryption.cpp")
            message(FATAL_ERROR "ENABLE_INTEROP_ENCRYPTION=ON requested, but src/interop_encryption.cpp is not present in this tree.")
        endif()
        add_library(interop_encryption src/interop_encryption.cpp)
        add_library(Overhauled::interop_encryption ALIAS interop_encryption)
        target_include_directories(interop_encryption PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(interop_encryption PUBLIC Threads::Threads)
        target_compile_definitions(interop_encryption PUBLIC OVERHAULED_INTEROP_ENCRYPTION=1)
        target_link_libraries(broker_service PUBLIC interop_encryption)
        list(APPEND OVERHAULED_INSTALL_TARGETS interop_encryption)
    endif()

    add_executable(broker_server src/broker_server_main.cpp)
    target_link_libraries(broker_server PRIVATE broker_service)
    install(TARGETS broker_server RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

    if(ENABLE_ETHOSU_DRM)
        target_sources(broker_service PRIVATE
            src/ethosu_u85_drm_executor.cpp
            src/ethosu_u85_sparse_spmv_executor.cpp)
        target_link_libraries(broker_service PUBLIC Overhauled::math_fabric)
        target_compile_definitions(broker_server PRIVATE OVERHAULED_HAS_ETHOSU_DRM=1)
        if(BUILD_TESTING)
            add_executable(ethosu_u85_sparse_spmv_test tests/ethosu_u85_sparse_spmv_test.cpp)
            target_link_libraries(ethosu_u85_sparse_spmv_test PRIVATE broker_service)
            add_test(NAME ethosu_u85_sparse_spmv_test COMMAND ethosu_u85_sparse_spmv_test)
        endif()
    endif()

    if(ENABLE_QNN)
        target_sources(broker_service PRIVATE src/qnn_inference_executor.cpp)
        target_include_directories(broker_service PRIVATE ${ONNXRUNTIME_QNN_INCLUDE_DIR})
        target_link_libraries(broker_service PUBLIC ${ONNXRUNTIME_QNN_LIBRARY})
        target_compile_definitions(broker_service PUBLIC OVERHAULED_HAS_QNN=1)
        add_custom_command(TARGET broker_server POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${ONNXRUNTIME_QNN_RUNTIME_DIR}"
                "$<TARGET_FILE_DIR:broker_server>")
    endif()
endif()

if(ENABLE_WASM_RUNTIME)
    if(NOT BUILD_BROKER)
        message(FATAL_ERROR "ENABLE_WASM_RUNTIME=ON requires BUILD_BROKER=ON.")
    endif()
    find_path(WASMTIME_INCLUDE_DIR wasmtime.h HINTS ${WASMTIME_ROOT}/include REQUIRED)
    find_library(WASMTIME_LIBRARY NAMES wasmtime HINTS ${WASMTIME_ROOT}/lib ${WASMTIME_ROOT}/lib64 REQUIRED)
    target_sources(broker_service PRIVATE src/wasm_composition.cpp)
    target_sources(broker_service PRIVATE src/wasm_worker_supervisor.cpp)
    if(BUILD_TESTING)
        add_executable(wasm_worker_supervisor_test tests/wasm_worker_supervisor_test.cpp)
        target_link_libraries(wasm_worker_supervisor_test PRIVATE broker_service Threads::Threads)
        add_test(NAME wasm_worker_supervisor_test COMMAND wasm_worker_supervisor_test)
        set_tests_properties(wasm_worker_supervisor_test PROPERTIES
            TIMEOUT 30
            FIXTURES_SETUP wasm_worker_supervisor)
    endif()
    target_include_directories(broker_service PUBLIC ${WASMTIME_INCLUDE_DIR})
    target_link_libraries(broker_service PUBLIC ${WASMTIME_LIBRARY})
    target_compile_definitions(broker_service PUBLIC OVERHAULED_HAS_WASM_RUNTIME=1)
    if(ENABLE_WASM_HANDOFF)
        target_sources(broker_service PRIVATE src/wasm_handoff_runtime_bridge.cpp)
        if(BUILD_TESTING)
            add_executable(wasm_handoff_runtime_bridge_test tests/wasm_handoff_runtime_bridge_test.cpp)
            target_link_libraries(wasm_handoff_runtime_bridge_test PRIVATE broker_service OpenSSL::Crypto)
            add_test(NAME wasm_handoff_runtime_bridge_test COMMAND wasm_handoff_runtime_bridge_test)
            set_tests_properties(wasm_handoff_runtime_bridge_test PROPERTIES
                FIXTURES_REQUIRED wasm_worker_supervisor)
        endif()
    endif()
    if(BUILD_TESTING)
        add_executable(wasm_composition_test tests/wasm_composition_test.cpp)
        target_link_libraries(wasm_composition_test PRIVATE broker_service)
        add_test(NAME wasm_composition_test COMMAND wasm_composition_test)
    endif()
endif()


if(ENABLE_WASMEDGE_RUNTIME)
    if(NOT BUILD_BROKER)
        message(FATAL_ERROR "ENABLE_WASMEDGE_RUNTIME=ON requires BUILD_BROKER=ON.")
    endif()
    find_path(WASMEDGE_INCLUDE_DIR wasmedge/wasmedge.h
        HINTS ${WASMEDGE_ROOT}/include REQUIRED)
    find_library(WASMEDGE_LIBRARY NAMES wasmedge
        HINTS ${WASMEDGE_ROOT}/lib ${WASMEDGE_ROOT}/lib64 REQUIRED)
    target_sources(broker_service PRIVATE src/wasmedge_runtime.cpp)
    target_include_directories(broker_service PUBLIC ${WASMEDGE_INCLUDE_DIR})
    target_link_libraries(broker_service PUBLIC ${WASMEDGE_LIBRARY})
    target_compile_definitions(broker_service PUBLIC OVERHAULED_HAS_WASMEDGE_RUNTIME=1)
    if(BUILD_TESTING)
        add_executable(wasmedge_runtime_test tests/wasmedge_runtime_test.cpp)
        target_link_libraries(wasmedge_runtime_test PRIVATE broker_service)
        add_test(NAME wasmedge_runtime_test COMMAND wasmedge_runtime_test)
        set_tests_properties(wasmedge_runtime_test PROPERTIES TIMEOUT 30)
    endif()
endif()


if(ENABLE_NVLINK_HARDWARE_TESTS)
    if(NOT BUILD_TESTING)
        message(FATAL_ERROR "ENABLE_NVLINK_HARDWARE_TESTS=ON requires BUILD_TESTING=ON.")
    endif()
    if(NOT HAS_CUDA)
        message(FATAL_ERROR "ENABLE_NVLINK_HARDWARE_TESTS=ON requires a CUDA compiler and toolkit. Use a CUDA/NVLink-capable runner.")
    endif()
    add_executable(nvlink_hardware_smoke_test tests/nvlink_hardware_smoke_test.cpp)
    target_link_libraries(nvlink_hardware_smoke_test PRIVATE nvlink_placement)
    add_test(NAME nvlink_hardware_smoke_test COMMAND nvlink_hardware_smoke_test)
    set_tests_properties(nvlink_hardware_smoke_test PROPERTIES LABELS "hardware;cuda;nvlink")
endif()

if(ENABLE_NUMA_HARDWARE_TESTS)
    if(NOT BUILD_TESTING OR NOT BUILD_BROKER)
        message(FATAL_ERROR "ENABLE_NUMA_HARDWARE_TESTS=ON requires BUILD_TESTING=ON and BUILD_BROKER=ON.")
    endif()
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "ENABLE_NUMA_HARDWARE_TESTS is supported only on Linux.")
    endif()
    add_executable(numa_payload_arena_hardware_test tests/numa_payload_arena_hardware_test.cpp)
    target_link_libraries(numa_payload_arena_hardware_test PRIVATE broker_service)
    add_test(NAME numa_payload_arena_hardware_test COMMAND numa_payload_arena_hardware_test)
    set_tests_properties(numa_payload_arena_hardware_test PROPERTIES
        LABELS "hardware;numa"
        TIMEOUT 60)
endif()

if(HAS_TENSORRT)
    add_executable(gpu_runtime_server src/gpu_runtime_server.cpp)
    target_include_directories(gpu_runtime_server PRIVATE ${TENSORRT_INCLUDE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(gpu_runtime_server PRIVATE Threads::Threads ${NVINFER_LIB} ${NVONNXPARSER_LIB} CUDA::cuda_driver CUDA::cudart)
    install(TARGETS gpu_runtime_server RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(BUILD_EXAMPLES)
    add_executable(example_minimal examples/minimal.cpp)
    target_link_libraries(example_minimal PRIVATE nvlink_placement)
    add_executable(example_multi_client examples/multi_client.cpp)
    target_link_libraries(example_multi_client PRIVATE nvlink_placement)
    add_executable(example_adi_server examples/adi_server_example.cpp)
    target_link_libraries(example_adi_server PRIVATE adi_server)
endif()

if(BUILD_BROKER AND ENABLE_WASM_HANDOFF_HTTP AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(wasm_handoff_httpd src/wasm_handoff_httpd.cpp)
    target_link_libraries(wasm_handoff_httpd PRIVATE broker_service Boost::json OpenSSL::SSL)
    install(TARGETS wasm_handoff_httpd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(BUILD_TESTING AND BUILD_BROKER AND ENABLE_WASM_HANDOFF_HTTP)
    add_executable(wasm_handoff_http_server_test tests/wasm_handoff_http_server_test.cpp)
    target_link_libraries(wasm_handoff_http_server_test PRIVATE broker_service OpenSSL::SSL)
    add_test(NAME wasm_handoff_http_server_test COMMAND wasm_handoff_http_server_test)
    set_tests_properties(wasm_handoff_http_server_test PROPERTIES TIMEOUT 15)
endif()

if(BUILD_TESTING AND BUILD_BROKER AND ENABLE_WASM_HANDOFF_HTTP AND UNIX)
    add_executable(wasm_handoff_http_live_test tests/wasm_handoff_http_live_test.cpp)
    target_link_libraries(wasm_handoff_http_live_test PRIVATE broker_service Boost::json OpenSSL::SSL)
    add_test(NAME wasm_handoff_http_live_test COMMAND wasm_handoff_http_live_test)
    set_tests_properties(wasm_handoff_http_live_test PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING AND BUILD_BROKER AND ENABLE_WASM_HANDOFF)
    add_executable(wasm_handoff_executor_test tests/wasm_handoff_executor_test.cpp)
    target_link_libraries(wasm_handoff_executor_test PRIVATE broker_service Threads::Threads)
    add_test(NAME wasm_handoff_executor_test COMMAND wasm_handoff_executor_test)
    set_tests_properties(wasm_handoff_executor_test PROPERTIES TIMEOUT 15)

    add_executable(wasm_handoff_receiver_test tests/wasm_handoff_receiver_test.cpp)
    target_link_libraries(wasm_handoff_receiver_test PRIVATE broker_service OpenSSL::Crypto)
    add_test(NAME wasm_handoff_receiver_test COMMAND wasm_handoff_receiver_test)
endif()

if(ENABLE_WASM_HANDOFF_HTTP AND NOT (BUILD_BROKER AND ENABLE_WASM_HANDOFF))
    message(FATAL_ERROR "ENABLE_WASM_HANDOFF_HTTP=ON requires BUILD_BROKER=ON and ENABLE_WASM_HANDOFF=ON.")
endif()

if(ENABLE_CRAWL_FABRIC_HTTP AND NOT BUILD_BROKER)
    message(FATAL_ERROR "ENABLE_CRAWL_FABRIC_HTTP=ON requires BUILD_BROKER=ON.")
endif()

if(BUILD_TESTING AND BUILD_BROKER AND ENABLE_CRAWL_FABRIC_HTTP)
    add_executable(crawl_fabric_http_server_test tests/crawl_fabric_http_server_test.cpp)
    target_link_libraries(crawl_fabric_http_server_test PRIVATE broker_service)
    add_test(NAME crawl_fabric_http_server_test COMMAND crawl_fabric_http_server_test)
    set_tests_properties(crawl_fabric_http_server_test PROPERTIES TIMEOUT 15)
endif()

if(BUILD_TESTING AND BUILD_BROKER)
    add_executable(crawl_worker_dispatch_test tests/crawl_worker_dispatch_test.cpp)
    target_link_libraries(crawl_worker_dispatch_test PRIVATE broker_service)
    add_test(NAME crawl_worker_dispatch_test COMMAND crawl_worker_dispatch_test)
    # Includes a deliberate >lease-TTL queue hold to verify the shared heartbeat.
    set_tests_properties(crawl_worker_dispatch_test PROPERTIES
        TIMEOUT 30
        LABELS "crawler;worker;lease")

    if(WIN32 OR APPLE)
        add_executable(numa_payload_arena_platform_test tests/numa_payload_arena_platform_test.cpp)
        target_link_libraries(numa_payload_arena_platform_test PRIVATE broker_service)
        if(WIN32)
            target_compile_definitions(numa_payload_arena_platform_test PRIVATE
                _WIN32_WINNT=0x0602 WINVER=0x0602)
        endif()
        add_test(NAME numa_payload_arena_platform_test COMMAND numa_payload_arena_platform_test)
        set_tests_properties(numa_payload_arena_platform_test PROPERTIES
            LABELS "platform;numa"
            TIMEOUT 30)
    endif()

    add_executable(multivariate_stats_test tests/multivariate_stats_test.cpp)
    target_link_libraries(multivariate_stats_test PRIVATE multivariate_stats)
    add_test(NAME multivariate_stats_test COMMAND multivariate_stats_test)
    foreach(test_name IN ITEMS brk2_protocol brk_conformance broker_protocol broker_service backend_dispatch broker_server_e2e broker_async_latency_benchmark worker_topology worker_scheduler geospatial_frame media_stream wasm_sandbox)
        add_executable(${test_name}_test tests/${test_name}_test.cpp)
        target_link_libraries(${test_name}_test PRIVATE broker_service Threads::Threads)
        add_test(NAME ${test_name}_test COMMAND ${test_name}_test)
    endforeach()
    target_compile_definitions(brk_conformance_test PRIVATE
        BRK_CONFORMANCE_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/protocol/brk-conformance-v1.corpus")
    if(ENABLE_RUST_CORE_PARITY)
        add_executable(rust_core_parity_test rust/tests/cpp_parity.cpp)
        target_include_directories(rust_core_parity_test PRIVATE rust/include src)
        target_compile_definitions(rust_core_parity_test PRIVATE
            BRK_CONFORMANCE_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/protocol/brk-conformance-v1.corpus")
        target_link_libraries(rust_core_parity_test PRIVATE broker_service Overhauled::rust_core
            Threads::Threads ${CMAKE_DL_LIBS} m)
        add_test(NAME rust_core_parity_test COMMAND rust_core_parity_test)
    endif()
endif()

install(TARGETS ${OVERHAULED_INSTALL_TARGETS}
    EXPORT OverhauledTensorRuntimeTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(DIRECTORY examples/ DESTINATION ${CMAKE_INSTALL_DATADIR}/overhauled/examples)
install(FILES LICENSE NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/overhauled)

set(OVERHAULED_CMAKE_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/OverhauledTensorRuntime)
configure_package_config_file(
    cmake/OverhauledTensorRuntimeConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/OverhauledTensorRuntimeConfig.cmake
    INSTALL_DESTINATION ${OVERHAULED_CMAKE_INSTALL_DIR}
    PATH_VARS CMAKE_INSTALL_LIBDIR)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/OverhauledTensorRuntimeConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(EXPORT OverhauledTensorRuntimeTargets
    FILE OverhauledTensorRuntimeTargets.cmake
    NAMESPACE Overhauled::
    DESTINATION ${OVERHAULED_CMAKE_INSTALL_DIR})
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/OverhauledTensorRuntimeConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/OverhauledTensorRuntimeConfigVersion.cmake
    DESTINATION ${OVERHAULED_CMAKE_INSTALL_DIR})

set(CPACK_PACKAGE_NAME "OverhauledTensorRuntime")
set(CPACK_PACKAGE_VENDOR "rakshas-oss")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_CONTACT "https://github.com/rakshas-oss/overhauled")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "rakshas-oss")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "NVLink-aware CPU/GPU/NPU task placement and broker runtime")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_GENERATOR "TGZ;ZIP")
if(UNIX AND NOT APPLE)
    list(APPEND CPACK_GENERATOR DEB RPM)
endif()
include(CPack)

message(STATUS "Build summary: HAS_CUDA=${HAS_CUDA}, HAS_CUBLAS=${HAS_CUBLAS}, HAS_TENSORRT=${HAS_TENSORRT}, ENABLE_NVENC=${ENABLE_NVENC}, ENABLE_SYCL=${ENABLE_SYCL}, BUILD_BROKER=${BUILD_BROKER}, ENABLE_CRAWL_FRONTIER_HTTP=${ENABLE_CRAWL_FRONTIER_HTTP}")
