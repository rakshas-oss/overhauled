# Overhauled Unity SDK (preview)

Unity 2022.3+ C# facade over the real Overhauled Math Fabric CPU reference kernels. The separately built C ABI plug-in exposes versioned vector addition and dot product. It does not select GPUs, share Unity graphics resources, or bypass broker/sandbox policy.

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
