# Math Fabric in Overhauled

Math Fabric is an in-process computational subsystem of Overhauled, not a
separate service, broker, scheduler, or required runtime process. Its public
CMake target is `Overhauled::math_fabric` and its umbrella header is
`math_fabric.h`.

## Initial CPU reference kernel set

The first integrated slice provides allocation-free C++17 primitives:

- Element-wise vector addition, subtraction and Hadamard multiplication.
- Scalar vector scaling.
- Dot product and numerically stable L2 norm.
- Row-major matrix multiplication with explicit dimensions and strides.
- Existing pairwise multivariate stream statistics through the umbrella header.

The caller owns all buffers and their lifetimes. Kernels do not allocate,
create worker threads, enqueue broker work, or alter the existing BRK1/BRK2,
WSM1, NXR1 or MED1 protocols. The implementation is a CPU reference path;
compiler auto-vectorization may optimize it, but no SIMD, CUDA, TensorRT, QNN
or NPU execution is claimed by this initial integration.

## Safety and numerical contract

Views must describe valid caller-owned storage. Present inputs must be finite.
Dimension, stride, pointer-range and output-overlap checks are performed before
execution. Exact in-place aliases are supported for element-wise vector
operations; partial overlap is rejected. Matrix multiplication requires
disjoint output storage. Operations validate their complete result before
writing, so invalid input or numeric overflow does not leave a partially
updated output buffer.

The API is synchronous and allocation-free. It is suitable for invocation
inside an existing Overhauled worker callback, but it does not create another
scheduler. Use one `MultivariateAccumulator` per worker or NUMA shard and
merge at an existing synchronization barrier; do not add a shared hot lock.

## YuKKi-OS boundary

YuKKi-OS remains responsible for distributed workload semantics, source and
dataset admission, logical affinity, deadlines, and advisory NUMA hints.
Overhauled owns local execution and the Math Fabric kernels. A future
integration may carry typed math-workload descriptors over an explicitly
versioned contract, but this change adds no broker opcode or wire field.
Native callers can use the library directly without a broker hop.

## Build and test

```sh
cmake -S . -B build-cpu -DBUILD_TESTING=ON -DBUILD_BROKER=ON \
  -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF
cmake --build build-cpu --target math_fabric_test --parallel
ctest --test-dir build-cpu --output-on-failure -R '^math_fabric_test$'
```

The existing `Overhauled::multivariate_stats` target remains installed for
source and build compatibility. New consumers should link
`Overhauled::math_fabric`, which re-exports the statistics dependency.
