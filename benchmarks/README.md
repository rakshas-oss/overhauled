# Benchmarks

## Rust migration comparison (1.22.0 preview)

To qualify the opt-in migration, use the same machine and Release configuration with `ENABLE_RUST_BROKER_DECODER` and `ENABLE_RUST_PORTABLE_RUNTIME` both OFF versus both ON. Enable `ENABLE_RUST_CORE_PARITY` and `BUILD_TESTING` in both native Linux static builds; keep workload, worker classes, NUMA placement, compiler, CUDA setting, repetition count and client pipeline depth identical. Run the existing worker-fabric and Math Fabric benchmark procedures below, retain raw reports, and compare throughput, per-class p95/p99 latency, queue wait, CPU and RSS. The Rust parity CI is functional evidence only; no A/B performance results for the preview are published here.


## Math Fabric CPU reference microbenchmark (v1.17.0)

The optional `math_fabric_benchmark` isolates the in-process CPU reference
kernels. It is disabled in normal builds and adds no runtime dependency or
broker/worker path:

```sh
cmake -S . -B build-math-bench -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF -DBUILD_BROKER=OFF -DBUILD_BENCHMARKS=ON \
  -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF
cmake --build build-math-bench --target math_fabric_benchmark --parallel
./build-math-bench/math_fabric_benchmark --iterations 50
```

It reports median and minimum nanoseconds per call across repeated samples for
vector add/dot/norm at 64, 1,024, 16,384 and 65,536 elements, and direct versus
prepared matrix multiplication at 16, 32 and 64 square dimensions. Inputs,
outputs, and matrix plans are created before the timed loops. The measurement
includes public API validation cost for each direct call. Results are CPU-only
microbenchmarks; they do not test registered hardware adapters, broker
scheduling, crawler workloads, energy use or end-to-end application throughput.

Use the same machine, compiler, optimization flags, CPU power profile and
iteration count for before/after comparisons. Retain raw output and report
sample dispersion; do not make cross-host or accelerator claims from these
numbers.

## Worker-fabric saturation benchmark

The mixed-class benchmark compares five configurations:

1. **Baseline:** the pre-NUMA/class-queue revision `accd334bd6964213cb6eb9c1eed295901b83b5e6`.
2. **Dedicated:** current `main`, with class-specific dedicated worker queues and no elastic threads.
3. **Elastic-1:** current `main`, with a total shared elastic pool capped at one thread.
4. **Elastic-2:** current `main`, with a total shared elastic pool capped at two threads.
5. **Elastic-4:** current `main`, with a total shared elastic pool capped at four threads.

The three elastic budgets share capacity across RealtimeSpatial, Throughput, and Inference. Each eligible class's individual ceiling is set to the selected budget, while `--workers-elastic` enforces the broker-wide total cap. The budget is therefore not multiplied by the number of eligible classes.

The benchmark is diagnostic. It must not be used to claim a performance gain from one unusually fast trial.

## Measurement protocol

The workflow uses Release binaries and an identical BRK2 request workload for all arms:

- 5% Control, 20% RealtimeSpatial, 50% Throughput, 5% ExactCpu, and 20% Inference.
- 1,024 binary64 features per request.
- 8 and 32 concurrent TCP clients.
- Pipeline depths 1 and 32.
- 64 warm-up requests per client and configuration, excluded from measured results.
- 256 measured requests per client and configuration.
- Ten repetitions per arm, rotating the order of all five configurations on each repetition to reduce order and host-load bias.
- The same dedicated worker counts are used for the dedicated and elastic arms; only the total elastic pool budget changes.

The driver timestamps each request immediately before its individual socket write, then records the timestamp when the correlated response is received. Responses are correlated by BRK2 request ID, so out-of-order completion does not mix up latency measurements. Percentiles use the nearest-rank definition.

Queue wait and service time are taken from broker response telemetry. Client-observed latency includes request transmission, queueing, execution, and response receipt; it is not a pure service-time metric.

The Linux resource sampler reads process CPU-time counters and resident pages from `/proc/<pid>/stat`. The report derives interval CPU utilization as a percentage of one logical CPU (values can exceed 100% for a multi-threaded process) and reports maximum sampled RSS. These are process-level estimates, not whole-machine energy or power measurements.

## Running it

Every pull request runs the lightweight Python validation job. The longer A/B measurement is manual:

1. Open **Actions → Worker Fabric Mixed-Class Saturation → Run workflow**.
2. Choose `standard` to use GitHub-hosted Ubuntu. This is suitable for repeatable CPU/workload comparisons, but its NUMA topology may expose only one node.
3. Choose `numa2` only when the repository has an online self-hosted runner labelled `self-hosted`, `linux`, `x64`, and `numa`, with at least two NUMA nodes visible inside the runner process's CPU affinity mask.

The `numa2` profile fails early when fewer than two nodes are visible. It also fails after the run unless RealtimeSpatial, Throughput, and Inference worker telemetry demonstrates execution on at least two distinct NUMA nodes in both the dedicated-only configuration and the largest elastic budget (four threads). The one- and two-thread budgets are still measured on NUMA runners, but are not independently required to span nodes because their smaller shared pools may legitimately remain local to one node.

The workflow builds the fixed historical baseline and the current `origin/main` revision. Run it against `main` when the goal is to measure the merged implementation.

## Interpreting results

Compare medians across all ten repetitions, and read the median absolute deviation (MAD) percentage alongside the throughput values. The summary reports total throughput for baseline, dedicated-only, and elastic budgets 1/2/4; percentage deltas for each budget against dedicated-only; per-class p95 queue wait and client-observed response latency at 32 clients/pipeline depth 32; throughput median absolute deviation (MAD) at the same load; and process CPU/RSS medians. A large MAD means the environment is too noisy for a strong conclusion. Inspect p95/p99 latency and class-specific queue wait before considering throughput alone.

The benchmark exercises CPU fallback and a synthetic vector transform. It does not establish GPU/NPU, WASM, geospatial, real application, power, or production workload performance. A one-node result cannot establish physical multi-node NUMA benefits. Keep production scheduler policy unchanged unless the measurements are stable and the improvements are repeatable under representative workload and topology.

## Adversarial rejection-path microbenchmarks

Alongside successful reference operations, the Math Fabric executable measures
the cost of rejecting NaN input, partial buffer overlap, numeric overflow and
overflowing matrix spans. Each fixture is set up before timing. These numbers
are validation-path measurements, not throughput claims. The CTest suite also
checks null non-empty views and verifies output sentinels/source data remain
unchanged after rejection. Do not construct benchmarks that rely on invalid
memory access or undefined behavior.
