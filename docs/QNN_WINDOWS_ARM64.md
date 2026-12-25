# Qualcomm GPU and NPU inference on Windows ARM64

> **Plain-language guide:** QNN is Qualcomm’s neural-computing interface, and HTP is its Hexagon Tensor Processor. These names refer to particular vendor support, not all NPUs. See the [glossary of abbreviations and terms](GLOSSARY.md).

Overhauled can optionally run a single-input/single-output float32 ONNX model
through ONNX Runtime's Qualcomm QNN execution provider. Select `htp` for the
Hexagon NPU or `gpu` for Adreno. The built-in CPU executor runs the same model
for explicit CPU requests and policy-approved fallback, so a fallback keeps
model semantics. Unsupported accelerator operators are rejected instead of
silently reporting CPU work as accelerator execution.

This is an inference path. It does not accelerate arbitrary C++, WebAssembly,
HTML parsing, network fetching, or crawler metrics. An application must
prepare model inputs and send a numeric inference request over BRK2.

## Requirements

- Windows ARM64 and the Qualcomm QNN-capable ONNX Runtime package.
- Visual Studio's ARM64 C++ build tools and CMake.
- A compatible ONNX model with one float32 input, one float32 output, fixed
  dimensions or at most one dynamic input dimension, and a flattened input
  matching the broker's packed-float64 request payload.
- For HTP, a QNN-compatible quantized/QDQ model with static shapes and
  supported operators. For Adreno, QNN GPU-compatible operators and shapes.

The HTP and GPU model files may differ. When they do, Overhauled loads a
matching CPU model session for each path so fallback uses the same model.

## Build

Download and extract the Qualcomm.ML.OnnxRuntime.QNN NuGet package for ARM64.
Pass its extracted package root to CMake:

```powershell
cmake -S . -B build-arm64 -A ARM64 `
  -DENABLE_CUDA=OFF `
  -DENABLE_QNN=ON `
  -DONNXRUNTIME_QNN_ROOT="C:/sdk/Qualcomm.ML.OnnxRuntime.QNN" `
  -DBUILD_BROKER=ON `
  -DBUILD_EXAMPLES=OFF
cmake --build build-arm64 --config Release
```

The QNN runtime DLLs beside the broker executable are copied from the extracted
NuGet package during the build.

## Run on the local PC

Bind the broker to loopback and supply whichever model paths are configured:

```powershell
.
build-arm64\Release\broker_server.exe 9090 `
  --bind-address 127.0.0.1 `
  --qnn-htp-model C:/models/inference-htp.onnx `
  --qnn-gpu-model C:/models/inference-adreno.onnx
```

Omit either model option to leave that device path disabled. An explicit BRK2
`device_preference=npu` selects HTP; `device_preference=gpu` selects Adreno.
The broker response's backend field is authoritative. QNN GPU does not have a
CUDA ordinal, so its `selected_gpu` value is `-1`; check `backend=gpu` to
distinguish it from CPU.

## YuKKi-OS and crawler scheduling

YuKKi-OS already carries a BRK2 worker class and preferred-NUMA hint. The new
inference submission API accepts a caller-supplied `WorkerDirective`, allowing
an inference subtask to keep its crawler/stream worker class and node hint
while separately requesting `gpu` or `npu`. The Overhauled worker queue
continues to schedule by worker class and advisory CPU NUMA node before model
execution. Neither hint claims physical placement of shared-memory model input
on an accelerator.

The crawler's current fetch, HTML extraction, and Wasm processor stages are
not inference stages, so they remain on the crawler's existing NUMA-aware
admission lanes and CPU/Wasm runtime. An application may add an explicit model
inference stage after feature preparation; only that stage should request an
accelerator. No automatic raw-page upload or model preprocessing is added.

## Limits

The generic broker inference payload is a packed array of IEEE-754 float64
values. The QNN adapter converts those values to float32 for its ONNX input and
converts the single float32 output tensor back to float64 for BRK2. Model
tokenization, image preprocessing, and task-specific postprocessing remain
the caller's responsibility. Actual speed depends on model support, tensor
shape, quantization, and transfer overhead; measure CPU, HTP, and GPU paths on
the target PC before choosing a default.
