# Overhauled Unity SDK 0.3.0 (preview)

> **Plain-language guide:** SDK means software development kit, UPM is Unity Package Manager, and API/ABI are program interfaces. Physical accelerator and Unity Editor qualification remain separate. See the [glossary of abbreviations and terms](../../../docs/GLOSSARY.md).

Included in the published Overhauled v1.21.0 release (introduced in v1.20.0); the SDK version remains 0.3.0. The v1.19.0 published release predates this integration; build the C ABI plug-in from the same reviewed revision as the package. The Unity package version is independent of the native runtime.

Unity 2022.3+ C# facade over the real Overhauled Math Fabric CPU reference kernels. The separately built C ABI plug-in exposes versioned vector addition and dot product. It does not automatically select GPUs, share Unity graphics resources, or bypass broker/sandbox policy.

## Install

In Unity Package Manager, Add package from git URL:
`https://github.com/rakshas-oss/Overhauled.git?path=/integrations/unity/package`
(or import the local package.json; pin a reviewed commit for repeatability).

From the same Overhauled revision build the native plugin (C++17 compiler and CMake):

```sh
cmake -S integrations/unity/native -B build-unity -DCMAKE_BUILD_TYPE=Release
cmake --build build-unity --config Release
ctest --test-dir build-unity -C Release --output-on-failure
```

Copy the resulting overhauled_unity.dll, liboverhauled_unity.so, or liboverhauled_unity.dylib into your project's Assets/Plugins. Configure Unity's plugin importer for the actual OS/CPU and Editor/Standalone player. Rebuild per target architecture. Native desktop support is the intended scope; this is not a bundled binary and mobile/WebGL are not supported.

```csharp
var a = new double[] { 1, 2, 3 };
var b = new double[] { 4, 5, 6 };
double dot = Rakshas.Overhauled.MathFabric.Dot(a, b); // 32
var output = new double[3];
Rakshas.Overhauled.MathFabric.Add(a, b, output); // 5, 7, 9
```

These are synchronous, bounded CPU operations. Avoid repeated heavy calls on the render thread; no direct access to Unity-owned GPU buffers. Managed marshalling may copy; zero-copy is not promised. Inputs and output remain caller-owned; do not mutate them concurrently. Native status failures throw and output is only usable on success.

## Tests

Run CTest as above. With the plugin imported, enable `"testables": ["com.rakshas.overhauled"]` and Unity Test Framework in the project manifest, then run EditMode tests. Without the native binary, exclude RequiresNativePlugin. Validate Mono/IL2CPP player builds for your target before deployment.

## Unity Job System

For caller-owned NativeArray<double> buffers, schedule bounded native CPU kernels via
`MathFabricJobs.ScheduleAdd(lhs, rhs, output, status, dependency)` or
`MathFabricJobs.ScheduleDot(lhs, rhs, scalar, status, dependency)`.
Each status is a separate NativeArray<uint> of length one (zero is success).
Use distinct non-overlapping output/status buffers and keep all buffers alive until completion.
These calls use the C ABI synchronously inside an IJob without managed array marshalling.
They do not use Burst or GPU device memory.

```csharp
// Schedule early in a frame; all arrays use TempJob or Persistent.
var handle = Rakshas.Overhauled.MathFabricJobs.ScheduleAdd(lhs, rhs, output, status);
// Later, before reading any output or disposing arrays:
handle.Complete();
if (status[0] == 0u) { /* output is ready */ }
```

Dependencies are supported, but completion alone is not numerical success. Inspect status
before consuming results or submitting dependent computations requiring valid output.
Never resize, dispose, unload the plugin, or reuse buffers while jobs are pending.
The Unity Job System controls worker scheduling; no backend placement is implied.
For policy-controlled GPU/NPU inference, use the YuKKi-OS Unity intent/VCF bridge and
the existing Overhauled BRK2 service; its operation is model-dependent, not equivalent
to the local Add or Dot kernels. No implicit offload or remote retry is performed.

## Hardware-resident simulation (optional SYCL)

With a DPC++ compiler and supported FP64 SYCL GPU/device-USM runtime, build the same native
plugin with the separate option:

```sh
cmake -S integrations/unity/native -B build-unity-sycl \
  -DCMAKE_CXX_COMPILER=icpx -DCMAKE_BUILD_TYPE=Release -DOH_UNITY_ENABLE_SYCL=ON
cmake --build build-unity-sycl --config Release
ctest --test-dir build-unity-sycl -C Release --output-on-failure
```

Import this variant instead of the default plugin, plus the necessary vendor runtime.
The default build exports the resident ABI but fails closed with Unavailable.
The device ordinal is local to the SYCL runtime; choose it only after the application's
authoritative placement checks. A fallback ordinal is rejected. This is not CUDA
graphics interop, Unity GraphicsBuffer/ComputeBuffer import, or an NPU backend.

Use a serialized owner on the Unity side, query available devices, then create a session
on an explicitly authorized ordinal. Four fixed-size device-USM vectors are allocated
per session (up to 65,536 doubles each; maximum four live/constructing/closing sessions).
The logical vector payload cap is 8 MiB across sessions; driver/context overhead is separate.
Uploads/downloads consume exactly one same-sized NativeArray<double> and complete
synchronously; never mutate or dispose the host array until the transfer returns.
Do not access arrays still owned by unfinished Unity jobs.

```csharp
// From a coroutine, after all producing Unity jobs completed successfully:
using (var resident = new Rakshas.Overhauled.ResidentSimulation(deviceOrdinal, lhs.Length))
{
    resident.Upload(0, lhs);
    resident.Upload(1, rhs);
    ulong first = resident.SubmitAdd(0, 1, 2);
    Rakshas.Overhauled.ResidentStatus status;
    while (!resident.TryComplete(first, out status)) yield return null;
    if (status != Rakshas.Overhauled.ResidentStatus.Ok) yield break;

    // Slot 2 stays on the device; no intermediate vector download/reupload.
    ulong second = resident.SubmitAdd(2, 1, 3);
    while (!resident.TryComplete(second, out status)) yield return null;
    if (status != Rakshas.Overhauled.ResidentStatus.Ok) yield break;
    resident.Download(3, output);
}
```

A single persistent host worker per session waits on the existing SYCL queue, rather
than blocking Unity's frame thread in the numerical operation. There is at most one
outstanding ticket (no hidden pending queue); completion is polled, consumed once, and
reports independent numerical/device status. Failed output is invalidated. Add is the
only resident kernel in this preview. Finite inputs are checked before upload and the
SYCL output is checked on device with only a scalar flag transferred to host.

For two adds above, vector traffic is two H2D inputs and one D2H result (3 * N * 8 bytes),
rather than staging intermediate vectors back to the host. Actual transfer timing,
runtime staging and device residency require hardware measurement. No graphics memory
sharing, peer transfer, zero-copy host-to-device guarantee or hardware placement
proof is inferred. A downloaded successful output can enter YuKKi-OS's existing
SimulationIntent/VCF boundary; never serialize a local session/ticket as a remote handle.

Dispose sessions explicitly before domain reload or plugin unload. Close drains queued
or running device work before freeing allocations; it can block if the device is slow
or stalled. Do not close on a render-critical path and never treat a timeout as completion.
Tests include a deterministic test-only CPU device adapter for lifecycle conformance
(not linked into the production plugin), default unavailable behavior, and the actual
device path where a compatible SYCL device exists. Hardware tests skip only when
no matching device is visible.
