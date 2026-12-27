# Guided setup — Overhauled

The same optional setup entry point is available in each Rakshas-OSS repository. It requires Python 3.8+ and the repository's existing build prerequisites, with no additional Python packages. On Windows use `py -3` or `python` instead of `python3`.

## Get started

From a checkout (use a published tag containing this setup script for reproducible source versions):

```sh
python3 scripts/setup.py
```

This makes a local release build using the recommended baseline, without a questionnaire. It never starts a server, crawler, assessment, intelligence sync, or other runtime job. Build tools can resolve/download ordinary build dependencies; setup does not install system packages, generate credentials, change system policy, write runtime configuration, or launch sibling repositories.

## Smart option polls

```sh
python3 scripts/setup.py --advanced
```

The wizard offers build profiles relevant to the detected host OS/architecture, labels missing required PATH tools, explains each profile's prerequisites and recommends the standard profile. It asks for an SDK root only on a profile that needs one, and does not ask to run native tests for cross-target artifacts. Release is the default; debug and local tests are explicit choices. Review the displayed commands before approving the build. Hardware capabilities, drivers, compiler compatibility, SDK versions and security qualification are not inferred from a tool name or platform.

Use these equivalent scriptable commands for CI and automation (no prompts):

```sh
python3 scripts/setup.py --list
python3 scripts/setup.py --profile standard --test --jobs 4
python3 scripts/setup.py --profile standard --dry-run
```

`--dry-run` prints commands without executing them. `--debug` requests a debug build; `--jobs N` limits build jobs (defaults to at most 8). `--advanced` requires a terminal. If a required command is missing or fails, the setup stops; it does not retry with a different backend or modify the selected profile.

## Profile options

| Profile | Build | Prerequisites / boundary |
|---|---|---|
| `standard` | CPU-only C++ broker (recommended) | CMake >= 3.18 and a C++17 compiler; no Cargo or accelerator SDK required. |
| `rust-preview` | Experimental Rust portable core | Native Linux static C++/Rust build; hardware and worker backends retain existing ownership. Host: Linux. |
| `cuda` | NVIDIA CUDA placement | CUDA toolkit/compiler required for acceleration; inspect CMake summary for actual support. Host: Linux, Windows. |
| `tensorrt` | TensorRT inference | Requires CUDA and a compatible TensorRT SDK. Host: Linux, Windows. Use `--sdk-root PATH` or `TENSORRT_ROOT`. |
| `nvenc` | NVENC media encoding | Requires CUDA and NVIDIA Video Codec SDK. Host: Linux, Windows. Use `--sdk-root PATH` or `NV_CODEC_SDK_ROOT`. |
| `sycl` | SYCL heterogeneous math | Select an installed -fsycl-capable compiler via CXX before first configure. |
| `ethosu` | Ethos-U DRM NPU | Physical execution needs compatible Linux DRM hardware and model bundle. Host: Linux. |
| `qnn` | Qualcomm QNN | Native Windows ARM64 and extracted QNN package required. Host: Windows. Use `--sdk-root PATH` or `ONNXRUNTIME_QNN_ROOT`. |
| `wasmtime` | Native Wasmtime runtime | Requires a compatible Wasmtime C API installation; see migration/runtime docs. Use `--sdk-root PATH` or `WASMTIME_ROOT`. |
| `wasmedge` | WasmEdge runtime | Requires a compatible WasmEdge C API installation. Use `--sdk-root PATH` or `WASMEDGE_ROOT`. |
| `authenticated-handoff` | Authenticated WASM handoff | Requires OpenSSL and Boost JSON; certificates and runtime configuration remain separate. |
| `numerical-worker` | Authenticated numerical SpMV worker | Requires OpenSSL and Boost; no listener is started. Host: Linux. |
| `frontier` | Authenticated crawler frontier coordinator | Requires OpenSSL and Boost JSON; no crawler or listener started. |

## Native tools and runtime configuration

The wizard is an optional build wrapper, not a replacement for Cargo or CMake. See the README CPU-only CMake quick start. All existing CMake options and combinations remain available through native CMake invocations. Profiles use isolated `build-setup-*` directories; SDK root and CMake configuration determine the directory key. Use an appropriate CMake generator, compiler and SDK installation; if changing compiler or generator, configure a fresh build directory using native CMake. The Rust preview is native Linux/static only and does not replace default C++ execution.

[Rust preview](RUST_MIGRATION.md) · [Math Fabric](MATH_FABRIC.md) · [QNN](QNN_WINDOWS_ARM64.md) · [Ethos-U85](ETHOSU_U85_BUNDLE.md) · [NVENC](NVENC_BACKEND.md) · [Wasmtime](WASM_RUNTIME_COMPOSITION.md) · [WasmEdge](WASMEDGE_RUNTIME.md) · [Deployment](../DEPLOYMENT_GUIDE.md).

The guided setup path does not change runtime scheduling, crawler throughput, wire protocols, authentication, permission checks, or evidence/authorization boundaries. Existing advanced build and deployment guides still apply.

Offline planner checks: `python3 scripts/test_setup.py`. These validate option handling and command generation; they do not qualify native or accelerator builds.
