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
