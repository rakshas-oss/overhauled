# Math Fabric in Overhauled

> **Plain-language guide:** The Math Fabric is a common interface for numerical work. CSR stores only useful sparse-matrix data and SpMV multiplies a sparse matrix by a vector. Device support remains conditional. See the [glossary of abbreviations and terms](GLOSSARY.md).

The 1.22.0 [Rust migration preview](RUST_MIGRATION.md) can optionally execute host vector operations, pairwise statistics, CSR validation and bounded CPU Lanczos control flow through existing native interfaces. Native dot/SpMV callbacks retain extended precision and device adapters remain native. The package default remains C++; this is not an accelerator qualification or performance comparison.

Math Fabric is included in the published [Overhauled v1.17.0 release](https://github.com/rakshas-oss/overhauled/releases/tag/v1.17.0).

Math Fabric is an in-process computational subsystem of Overhauled, not a
separate service, broker, scheduler, or required runtime process. Its public
CMake target is `Overhauled::math_fabric` and its umbrella header is
`math_fabric.h`.

## Heterogeneous execution model

Math Fabric is a capability-described execution fabric, not a CPU abstraction
that every accelerator must emulate. The direct CPU kernels below are a
reference implementation and a convenient host path; they are not the
architectural center of the subsystem.

The backend contract exposes:

- Backend identity and explicit operation, scalar-type, and memory-domain
  capability masks.
- Per-backend alignment, strided-tensor, asynchronous-execution, peer-memory,
  and mixed-memory-domain capabilities.
- Non-owning buffer descriptors with memory domain, device ordinal, opaque
  native handle, host address where applicable, and an explicit lifetime
  owner token.
- A generic invocation descriptor whose dimensions and operation parameters
  remain backend-defined.
- Allocation-free selection over a caller-owned backend list, with optional
  preferred-backend and strict no-fallback policies.

A CUDA backend can retain CUDA device pointers and stream semantics; an NPU
backend can retain its native allocations and queue model; a WASM backend can
use linear-memory offsets/handles. Math Fabric does not map, stage, migrate, or
copy these buffers during selection. The selected backend owns execution and
must honor the descriptors' lifetime and memory-domain contracts. Mixed
host/device or peer-memory operations are advertised explicitly rather than
assumed.

### Architecture-neutral SYCL integration boundary

SYCL is represented as a distinct backend identity in the capability contract.
It is not a vendor identity: an initialized SYCL adapter must report the
operations, scalar types, memory domains, alignment, asynchronous behavior and
peer-memory features it can actually execute on its selected device. Device
selection and queue/context construction belong to that adapter's initialization
path, not to the generic backend selector.

The initial contract reuses the generic `accelerator_device` memory domain.
A SYCL USM allocation must not be treated as CUDA device memory, and a CUDA
allocation must not be treated as SYCL memory. Adapters must reject unsupported
native handles and domains. The generic selector does not infer interoperability
from a shared physical device or vendor.

YuKKi-OS remains the source of system-level placement context: device inventory,
NUMA topology, workload locality, memory policy and queue-pressure hints.
Overhauled validates those hints against its local SYCL device capabilities and
executes directly on the selected backend. Placement hints are advisory unless
the platform adapter can verify enforcement; telemetry must distinguish
honored, rejected and fallback placement. This boundary adds no broker hop,
wire-protocol field, or scheduler inside Math Fabric.

This contract addition does not itself provide a SYCL runtime adapter or claim
that a SYCL device is available. Hardware execution is only claimed once an
optional adapter, its runtime initialization, and device-backed conformance
tests are integrated. CUDA, QNN HTP and Ethos-U85 paths remain independent.

The backend interface is an extension seam in this change, not a claim that
CUDA, TensorRT, QNN, Ethos-U85, or WASM adapters are already implemented.
Only register adapters that exist, are initialized, and can truthfully report
their capabilities. If a requested device backend is mandatory, set
`require_preferred_kind`; selection then fails closed instead of silently
routing to CPU. If fallback is permitted, it remains an explicit caller policy.

## Initial CPU reference kernel set

The first integrated CPU slice provides allocation-free C++17 primitives:

- Element-wise vector addition, subtraction and Hadamard multiplication.
- Scalar vector scaling.
- Dot product and numerically stable L2 norm.
- Row-major matrix multiplication with explicit dimensions and strides.
- Existing pairwise multivariate stream statistics through the umbrella header.

These direct APIs operate on caller-owned host buffers. They do not allocate,
create worker threads, enqueue broker work, or alter the existing BRK1/BRK2,
WSM1, NXR1 or MED1 protocols. No SIMD, CUDA, TensorRT, QNN or NPU execution is
claimed by this initial CPU implementation.

## Safety and numerical contract

CPU views must describe valid caller-owned storage. Present inputs must be
finite. Dimension, stride, pointer-range and output-overlap checks are performed
before execution. Exact in-place aliases are supported for element-wise vector
operations; partial overlap is rejected. Matrix multiplication requires
disjoint output storage. Operations validate their complete result before
writing, so invalid input or numeric overflow does not leave a partially
updated output buffer.

Backend buffer descriptors are non-owning: callers keep allocations, queues,
and device contexts alive through completion. The fabric does not infer that
a host address is valid for a device backend. A backend must reject unsupported
domains or layouts rather than reinterpret a foreign pointer.

The CPU API is synchronous and allocation-free. A `MatmulPlan` validates
matrix views once and exposes disjoint `MatrixTile` execution. Callers may
submit those tiles to the existing Overhauled worker pool and keep the plan and
buffers alive until all callbacks complete. Tiles must not overlap in output;
the plan adds no worker pool, broker hop, allocation, or hidden synchronization.
Use one `MultivariateAccumulator` per worker or NUMA shard and merge at an
existing synchronization barrier; do not add a shared hot lock.

YuKKi-OS may use its optional thread-local Lorenz signal to break ties between
equally loaded crawler lanes. That signal is not a tile-cost estimate and must
not override queue pressure, explicit NUMA affinity, device residency, backend
capability, or deadlines. Math Fabric itself remains deterministic and does not
depend on the chaos engine. A caller may use the same tie-break signal when
choosing among equivalent tile workers, but it must remain outside numerical
kernels and be disabled unless benchmarks show a benefit.

## YuKKi-OS boundary

YuKKi-OS remains responsible for distributed workload semantics, source and
dataset admission, logical affinity, deadlines, and advisory NUMA hints.
Overhauled owns local execution, backend selection, and Math Fabric kernels.
YuKKi-OS may request a backend preference and placement constraints through a
future explicitly versioned contract; Overhauled validates those requests
against locally registered capabilities. This change adds no broker opcode,
wire field, scheduler hop, or protocol dependency.

## Heuristic and adversarial qualification

Backend selection is deterministic capability filtering over the caller-provided
backend order. It is not a latency predictor, autotuner, learned cost model, or
claim that the first matching device is fastest. A preferred kind is considered
only when it satisfies every requested capability. With
`require_preferred_kind` enabled, absence of a compatible preferred backend
returns `backend_unavailable`; it must not fall back to CPU.

The CPU reference path validates finite inputs, dimensions, strides, pointer
ranges, output aliases and complete-result overflow before writing. Exact
in-place element-wise aliases are permitted; partial overlap is rejected.
Matrix outputs must be disjoint from inputs. Prepared matrix tiles must be
non-empty, in range and disjoint when submitted concurrently. Capability
descriptors are declarations supplied by an adapter, not independently
verified hardware attestations.

The adversarial suite should include NaN/Inf input, non-finite scale factors,
dot/matrix overflow with sentinel outputs unchanged, partial-overlap ranges,
extreme dimensions/strides that overflow address arithmetic, null backend
arrays, missing memory-domain/feature flags, invalid tile boundaries and
strict preferred-backend failure. Keep all tests bounded and deterministic;
do not introduce expensive validation inside an unrelated broker hot path.
### Adversarial rejection-path measurements

The CPU benchmark also measures deterministic rejection paths for non-finite
vector input, partial input/output overlap, numeric overflow, and matrix spans
whose address arithmetic would overflow. These cases measure validation cost
and verify rejection status; the test suite separately verifies that failed
operations leave output sentinels and source buffers unchanged. They are not
attack-throughput tests and they must never use malformed pointers that would
be dereferenced or invoke undefined behavior.
## Build and test

```sh
cmake -S . -B build-cpu -DBUILD_TESTING=ON -DBUILD_BROKER=ON \
  -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF
cmake --build build-cpu --target math_fabric_test --parallel
ctest --test-dir build-cpu --output-on-failure -R '^math_fabric_test$'
```

The backend-selection tests use capability stubs to verify device-domain
matching, alignment/feature requirements, preferred-backend selection and
strict no-fallback behavior. The adversarial test cases also verify output
sentinels remain unchanged after invalid input or overflow. These tests do not
claim hardware execution. The existing `Overhauled::multivariate_stats` target
remains installed for source and build compatibility. New consumers should link
`Overhauled::math_fabric`, which re-exports the statistics dependency.


Build and run the optional direct CPU microbenchmark (not part of default builds):

```sh
cmake -S . -B build-math-bench -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF -DBUILD_BROKER=OFF -DBUILD_BENCHMARKS=ON \
  -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF
cmake --build build-math-bench --target math_fabric_benchmark --parallel
./build-math-bench/math_fabric_benchmark --iterations 50
```

The benchmark covers vector operations at multiple sizes, direct and prepared
matrix multiplication, and reports median/minimum nanoseconds per call over
repeated samples. Its setup, allocations and matrix-plan preparation occur
outside timed loops. Record the compiler, CPU, OS, build flags and raw output
when comparing hosts. It does not establish accelerator performance, power
consumption, broker throughput or production application speed.


## Sparse eigensolver foundation (R1)

The sparse reference layer starts with a bounded, non-owning canonical CSR
contract in `sparse_eigen.h`. It is part of `Overhauled::math_fabric` and
does not add a scheduler, broker hop, device dependency, or crawler ingestion
work to the hot path.

The current CPU reference primitives provide:

- CSR structure validation with bounded row and nonzero counts.
- Strictly increasing, in-range column indices per row.
- Finite coefficient validation and optional symmetric-matrix validation.
- Allocation-free CSR sparse matrix/vector multiplication (SpMV).
- Input/output overlap rejection and preflight overflow checking so a failed
  operation leaves the output unchanged.

The bounded CPU Lanczos reference is now included through `sparse_lanczos.h`.
It computes the largest algebraic eigenpair using deterministic initialization,
two-pass full reorthogonalization, and a bounded Jacobi diagonalization of the
projected tridiagonal matrix. Workspace is caller-owned, capacity-checked, disjoint, and capped at 32 MiB for the Krylov basis;
the solver performs no allocation, thread creation, scheduler calls, or device
transfers. Results include a Ritz residual estimate and an explicit convergence
flag, so callers can reject insufficiently converged results rather than
silently treating them as exact.

The implementation is a CPU numerical reference, not yet a GPU adapter,
distributed partition protocol, or performance claim. Accelerator and
multi-node work must be compared against this path without changing the
existing Chaos Engine tie-breaking or crawler scheduling semantics.

Build and run the sparse reference test:

```sh
cmake -S . -B build-cpu -DBUILD_TESTING=ON -DBUILD_BROKER=ON \\
  -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF
cmake --build build-cpu --target sparse_eigen_test --parallel
ctest --test-dir build-cpu --output-on-failure -R '^sparse_eigen_test$'
```


Build and run both sparse CPU reference tests:

```sh
cmake -S . -B build-cpu -DBUILD_TESTING=ON -DBUILD_BROKER=ON \\
  -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF
cmake --build build-cpu --target sparse_eigen_test sparse_lanczos_test --parallel
ctest --test-dir build-cpu --output-on-failure -R '^sparse_(eigen|lanczos)_test$'
```


## Optional CUDA sparse primitive (R3)

When CMake detects a CUDA compiler and toolkit, Math Fabric also builds an
optional single-device CSR SpMV primitive. The CPU implementation remains the
portable reference and the CUDA-disabled build provides an explicit
`unavailable` result rather than requiring CUDA at runtime.

The CUDA operation validates canonical CSR input on the host, bounds combined
temporary transfer storage to 512 MiB, uses temporary device buffers, and
commits output only after the device result has been copied back and checked
for finite values. It does not create a worker, alter the active device, call
the scheduler, or touch crawler ingestion. CUDA hardware tests are skipped
when no usable device is present.

This is a GPU sparse-kernel foundation, **not yet a GPU Lanczos eigensolver**.
A complete GPU eigensolver must keep Krylov vectors and reorthogonalization
on-device across iterations; repeatedly copying vectors for each CPU Lanczos
iteration would erase much of the acceleration and is deliberately not used.
Benchmark crossover against CPU SpMV before enabling any automatic dispatch.

CUDA build and test:

```sh
cmake -S . -B build-cuda -DBUILD_TESTING=ON -DENABLE_CUDA=ON
cmake --build build-cuda --target sparse_eigen_test sparse_lanczos_test sparse_eigen_cuda_test --parallel
ctest --test-dir build-cuda --output-on-failure -R '^sparse_(eigen|lanczos|eigen_cuda)_test$'
```


## CUDA-resident Lanczos backend

The optional `cuda_lanczos_largest_eigenpair` API is declared in
`sparse_lanczos_cuda.h`. It is a separate single-device path; the bounded CPU
Lanczos implementation remains the portable numerical reference and is not
modified or implicitly dispatched to CUDA.

For each solve, the backend uploads the validated CSR matrix once and retains
the Krylov basis and work vectors on the GPU. SpMV, vector updates, and both
passes of full reorthogonalization operate on device-resident data. The small
projected Jacobi eigensolve remains on the host. Only scalar reduction results,
the compact projected coefficients, and the final eigenvector cross the
device boundary.

The API enforces the existing 32 MiB Krylov-basis cap and a total device
allocation budget no larger than 512 MiB. It uses deterministic initialization,
reports the Ritz residual and convergence state, and leaves caller output
unchanged on failure. CUDA-disabled builds provide an explicit
`CudaStatus::unavailable` stub.

The initial scalar reductions are deterministic serial device kernels. This
keeps the numerical path straightforward but may limit throughput; no speedup
is claimed until end-to-end CPU/GPU crossover benchmarks exist. The dedicated
CUDA CI workflow compiles the CUDA translation unit and runs the sparse tests.
A hardware test that skips on a runner without an attached GPU is not evidence
of physical-device execution. This backend does not modify crawler ingestion,
broker operations, or scheduler policy.


## Sparse Lanczos crossover benchmark

The opt-in `sparse_lanczos_benchmark` compares the caller-workspace CPU
reference with the optional one-shot CUDA-resident solver on the same generated
symmetric five-diagonal CSR matrix. It reports median solve latency, convergence,
residuals and eigenvalue agreement. CUDA timings include the current CUDA API's
allocation, matrix upload, scalar synchronization, result transfer and teardown;
CPU workspace allocation is outside its timed loop. This is an end-to-end API
comparison, not a kernel-only comparison.

Build it on a CPU host:

```sh
cmake -S . -B build-lanczos-bench -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF -DBUILD_BROKER=OFF -DBUILD_BENCHMARKS=ON \
  -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF
cmake --build build-lanczos-bench --target sparse_lanczos_benchmark --parallel
./build-lanczos-bench/sparse_lanczos_benchmark --rows 2048 --iterations 24 --samples 5
```

On a CUDA host, configure with `-DENABLE_CUDA=ON` and run the same command.
The benchmark reports CUDA as unavailable when no device is visible; that is a
valid CPU-only smoke run, not a GPU measurement. Vary row count and iteration
count, preserve the raw output, and record GPU model, driver/toolkit, CPU,
compiler and build flags. Do not infer a dispatch threshold from one matrix or
one host. Automatic CPU/GPU dispatch remains disabled, and no benchmark is
inserted into crawler or broker execution paths.


## Multi-GPU sparse execution: topology discovery foundation

The first multi-GPU increment adds a bounded, read-only CUDA topology snapshot
through `sparse_lanczos_multi_cuda.h`. It reports each visible device's
ordinal, compute capability, multiprocessor count, global-memory capacity, and
the directed peer-access capability matrix.

This API is deliberately discovery-only. It does not change the active CUDA
device, enable peer access, allocate device memory, create streams, partition a
matrix, or start work. The snapshot is capped at 16 devices; a larger visible
set is rejected rather than truncated. The caller's output remains unchanged
when discovery fails. Peer capability is advisory: it does not guarantee that
a peer transfer or allocation will succeed at execution time.

This is the admission layer for later row-partitioned CSR SpMV and coordinated
multi-device Lanczos. Those operations must separately budget each device,
define deterministic partial-result aggregation, and fail closed on device
loss or resource exhaustion. Until multi-GPU numerical and performance tests
run on physical hardware, the existing single-GPU and CPU paths remain the
only solver execution paths. No crawler, broker, scheduler, or automatic
dispatch integration is introduced.


## Bounded multi-GPU row partition planning

The multi-GPU topology snapshot is now paired with a CPU-testable partition
planner in `sparse_lanczos_partition.h`. It divides canonical symmetric CSR
matrices into contiguous row ranges in stable device-ordinal order, weighting
the ranges by reported multiprocessor counts. Each planned device slice
includes its local CSR offsets/indices/values, a full input vector, and its
local output vector in a checked memory estimate. The caller supplies a
per-device ceiling; the planner also respects each device's reported global
memory capacity.

Planning is allocation-free and does not enable peer access, create streams,
change the active CUDA device, launch kernels, or enqueue work. Results and
the output count are committed only after every partition passes validation
and budget checks. If a device cannot fit its assigned slice, the entire plan
fails closed rather than silently dropping a device or falling back.

This is deliberately not multi-GPU execution yet. The next step is a
separate opt-in partitioned SpMV implementation with explicit device
allocation, per-device failure cleanup, cancellation checks, and fixed-order
host aggregation. The single-GPU and CPU Lanczos solvers remain unchanged;
no automatic dispatch or crawler/scheduler integration is introduced.

Build and run the CPU-only planner test:

```sh
cmake -S . -B build-cpu -DBUILD_TESTING=ON -DENABLE_CUDA=OFF
cmake --build build-cpu --target sparse_lanczos_partition_test --parallel
ctest --test-dir build-cpu --output-on-failure -R '^sparse_lanczos_partition_test$'
```


## Opt-in partitioned multi-GPU SpMV

The next execution increment exposes `csr_spmv_multi_cuda` through
`sparse_lanczos_multi_spmv.h`. It consumes an explicit topology snapshot and
the bounded row plan, assigns disjoint contiguous CSR rows to the listed
devices, and computes one output segment per device. Each device receives only
its local CSR slice plus a copy of the input vector; partial row outputs are
copied into a private host staging buffer in topology order. The caller's
output is committed only after every device succeeds and the original CUDA
device selection has been restored.

The first implementation deliberately serializes device submissions rather
than creating concurrent streams. This is a correctness/resource-control
baseline, not a claim of multi-GPU speedup. It avoids peer-access assumptions,
keeps peak temporary device allocation bounded to one device at a time, and
makes row ownership and output assembly deterministic. Cancellation is
cooperative between device stages and returns `CudaStatus::cancelled`; any
failure leaves caller output unchanged. CPU-only builds return
`CudaStatus::unavailable`.

The primitive is opt-in and is not wired into Lanczos iteration, crawler
workers, broker scheduling, or Chaos Engine dispatch. It remains a correctness
baseline; no automatic dispatch or speedup claim is made.

On a host with at least two CUDA devices, build and run
`sparse_lanczos_multi_spmv_cuda_test`. It compares the partitioned result
against the CPU reference and checks cancellation and output preservation. On
single-device or CPU-only hosts, the hardware test is skipped; CUDA toolkit CI
proves compilation but cannot prove multi-device runtime correctness.


## Concurrent multi-GPU SpMV submission

The opt-in `csr_spmv_multi_cuda_concurrent` variant submits each planned row
partition to a separate non-blocking CUDA stream on its owning device. The
host prepares each device's bounded CSR/input buffers in stable topology order,
then queues the row kernel and an asynchronous device-to-host copy into pinned
staging memory. Work on earlier devices can execute while later devices are
prepared and submitted. The host synchronizes every stream before checking the
complete result and committing output in fixed row order.

The caller supplies both a per-device allocation ceiling and a total device
allocation ceiling. The planner's per-device estimates are summed with checked
arithmetic before any CUDA allocation; pinned host result staging is separately
capped at 512 MiB. Duplicate device ordinals are rejected. No peer access,
NVLink assumption, persistent allocation, worker thread, broker hop, or
scheduler integration is introduced. Cancellation and any submission,
execution, copy, cleanup, or device-restore failure leave caller output
unchanged; teardown synchronizes and releases every device's temporary stream
and buffers before returning.

The implementation overlaps device kernels, but H2D staging is currently
synchronous and this is not a measured speedup claim. The serialized API
remains available as the reference path. The concurrent entry point is not
connected to Lanczos iterations, crawler workers, broker scheduling, or Chaos
Engine tie-breaking. A separate physical multi-GPU benchmark and fault-injection
validation are still required before changing the default execution strategy
or introducing automatic dispatch.

The CUDA test compares both multi-GPU variants with the CPU reference, checks
total-budget rejection and cancellation output preservation, and requires two
visible devices. Hosted CUDA toolkit CI validates compilation; only a runner
with at least two physical CUDA devices can establish runtime correctness.


## Multi-GPU SpMV crossover benchmark

The opt-in `sparse_multi_gpu_spmv_benchmark` compares the CPU CSR reference,
the serialized partitioned multi-GPU path, and the concurrent multi-GPU path
on the same deterministic symmetric five-diagonal matrix. It validates both
multi-GPU outputs against the CPU result before reporting medians and ratios.
The reported GPU timings include temporary allocations, host/device transfers,
synchronization, and teardown; they are end-to-end API timings rather than
kernel-only measurements.

Build with `-DBUILD_BENCHMARKS=ON` and run:

```sh
./build-cuda/sparse_multi_gpu_spmv_benchmark --rows 262144 --samples 7
```

At least two visible CUDA devices are required for multi-GPU timings. CPU-only
and single-device runs still exercise the CPU benchmark and exit successfully
with an explicit multi-GPU-unavailable message. The benchmark uses a 1 GiB
per-device and 4 GiB aggregate device-memory ceiling. Record all GPU models,
driver/toolkit, CPU, compiler and build flags alongside raw output. Sweep
multiple matrix sizes and repeat on the target hardware; a single result is not
a general dispatch threshold. Automatic dispatch remains disabled, and this
diagnostic is not part of crawler, broker, or Chaos Engine hot paths.

## Persistent multi-GPU SpMV session

The opt-in `MultiGpuSpmvSession` API in `sparse_lanczos_multi_session.h`
provides the reusable execution resources needed by an iterative multi-GPU
solver. Session creation validates and partitions the symmetric CSR matrix,
uploads each device's local CSR slice once, and creates one stream plus
reusable input/output buffers per device. The source CSR storage is no longer
needed after successful creation.

Each `cuda_lanczos_multi_spmv_session_apply` copies the current Krylov input
vector into bounded pinned host staging, submits asynchronous vector transfers,
partition kernels, and result copies on the existing per-device streams, then
drains all submitted streams. Results are assembled by their fixed row ranges
and committed only after finite-value checks and restoration of the caller's
active CUDA device. Repeated applies reuse the resident matrix, streams, and
device allocations; they do not re-upload CSR or allocate device buffers per
iteration.

The session enforces the partition planner's per-device memory ceiling, a
caller-supplied aggregate device-memory ceiling, and a combined 512 MiB cap for
pinned host input/output staging. It does not enable peer access or assume
NVLink. A session supports one active apply at a time; callers must serialize
access to an individual session. Cancellation drains already submitted work
before returning and never commits a partial output. Runtime or stream failures
poison the session; destroy must release all resources and may be retried if
CUDA reports a cleanup failure.

This is the persistent multi-GPU SpMV execution foundation, **not yet a
multi-GPU Lanczos solver**. Krylov basis management, deterministic scalar
reductions, two-pass reorthogonalization, and projected eigensolve integration
remain in the next solver-layer increment. The CPU reference and existing
single-GPU solver are unchanged. No automatic dispatch, crawler/broker
integration, scheduler calls, or Chaos Engine tie-breaking changes are made.
Hosted CUDA toolkit CI validates compilation and CPU-only fallback; physical
two-GPU runtime correctness and end-to-end crossover measurements remain
required before enabling this path by default.


## Multi-GPU Lanczos solver (R5)

The opt-in `cuda_lanczos_multi_largest_eigenpair` API in
`sparse_lanczos_multi.h` adds an executable multi-GPU Lanczos solver on top
of the persistent `MultiGpuSpmvSession`. It uses the existing deterministic
seeded initialization and largest-algebraic-eigenpair contract, applies the
partitioned multi-GPU CSR operator on every Krylov iteration, performs
two-pass full reorthogonalization in a fixed host reduction order, solves the
bounded projected tridiagonal problem, reconstructs and normalizes the Ritz
vector, and reports its residual and convergence state.

**Execution boundary:** this first complete solver increment keeps the
partitioned CSR and repeated SpMV resources resident on the participating
GPUs, but retains the Krylov basis and scalar reductions in bounded host
workspace. Consequently each iteration stages the current vector to the
multi-GPU session and returns the product for host-side recurrence and
orthogonalization. This is a correctness-first multi-GPU eigensolver, not yet
a fully device-resident distributed Krylov implementation and not a speedup
claim. The next performance increment should move basis segments and
orthogonalization onto the devices and reduce only deterministic partial
scalars, after physical multi-GPU correctness is established.

The API enforces the existing 32 MiB Krylov-basis ceiling, caller-selected
per-device and aggregate device-memory ceilings, finite-value checks,
cooperative cancellation, transactional output/result publication and
retryable session cleanup. It does not alter the CPU or single-GPU solver,
enable peer access, assume NVLink, invoke broker/scheduler code, modify crawler
throughput, or change Chaos Engine tie-breaking semantics. CUDA-disabled
builds return `CudaStatus::unavailable`.

The two-GPU hardware test compares the eigenvalue, residual and reconstructed
eigenvector against the known spectrum and verifies deterministic repeated
runs, cancellation and budget rejection. The CPU-only stub test verifies
unavailable behavior and output preservation. CUDA toolkit CI compiles the
implementation; physical two-GPU execution remains necessary to validate
runtime behavior. No automatic dispatch is enabled.

Build and run the multi-GPU test on a host with at least two visible CUDA
devices:

```sh
cmake -S . -B build-cuda -DBUILD_TESTING=ON -DENABLE_CUDA=ON
cmake --build build-cuda --target sparse_lanczos_multi_cuda_test --parallel
ctest --test-dir build-cuda --output-on-failure -R '^sparse_lanczos_multi_cuda_test$'
```


## Bounded NPU sparse SpMV adapter

The NPU sparse execution extension is documented separately in [NPU sparse Lanczos](NPU_SPARSE_LANCZOS.md). The shared NpuSpmvExecutor contract wraps one CSR SpMV with canonical-structure, finite-value, cancellation and workspace validation. Its staged-output contract ensures a failed adapter call does not partially overwrite caller output; an overload accepts caller-owned scratch for repeated Lanczos iterations.

The optional Qualcomm QNN HTP implementation is a matrix-specific, quantized SpMV adapter, not a generic FP64 sparse engine. It selects the QNN HTP/NPU device explicitly, disables CPU execution-provider fallback, and binds each generated model to a CSR fingerprint and empirical calibration envelope. The host-side Lanczos recurrence, FP64 reductions, reorthogonalization and residual validation remain outside the NPU graph. No complete NPU Lanczos solver, Snapdragon hardware qualification or Ethos-U85 sparse SpMV adapter is claimed.


## YuKKi-OS Chaos Crawler benchmark integration

The opt-in CMake target
`yukki_chaos_crawler_solver_benchmark` consumes the versioned YCSR1 CSR
artifact emitted by YuKKi-OS's deterministic Chaos Crawler benchmark binary.
It validates the interchange envelope and symmetric CSR, applies the existing
bounded CPU Lanczos reference with caller-owned workspace, and writes a
machine-readable result containing matrix dimensions, nonzeros, iteration
count, eigenvalue, residual, convergence and median solver latency.

The cross-repository CI workflow builds this target with CUDA disabled and
runs it against the exact CSR bytes produced by
`crawler_sparse::build_gram_csr`. This validates the data-to-CPU-eigenpair
boundary without copying or regenerating the matrix in the solver stage.
The benchmark is opt-in and is not linked into runtime targets.

This first integration does not claim live HTTP crawling, HTML/WASM
extraction, remote frontier execution, broker job submission, or accelerator
execution. CUDA and multi-GPU solver benchmarks remain separate until a
hardware-enabled workflow can verify physical devices and report actual
backend telemetry. No automatic dispatch policy is introduced.


## Crawler subsystem boundary

Overhauled interoperates with three distinct YuKKi-OS systems without owning
or merging their crawler lifecycles:

- The **NUMA-aware crawler** owns crawler-side locality advice and page-buffer
  placement evidence. Overhauled's broker payload-arena placement is a
  separate allocation domain and does not attest to YuKKi page buffers,
  Tokio tasks, WASM linear memory, datasets or accelerator memory.
- The **production network-asset WASM HTTP crawler** owns URL policy, DNS
  validation/pinning, robots enforcement, HTTP fetching, extraction and
  worker-local optional WASM processing. Overhauled's opt-in
  `crawl-fabric/1` service coordinates bounded URL metadata and leases only;
  it does not fetch URLs or receive page bodies.
- The **Chaos Crawler** owns structured observation meaning, Chaos scheduling
  semantics and sparse workload preparation in YuKKi-OS. Overhauled Math
  Fabric owns the supported numerical kernels and solver backends for
  explicitly submitted, validated workloads.

Do not route ordinary crawler fetching through the broker, use URL leases as
numerical partition leases, or infer accelerator execution from a compiled
target or requested backend. The hermetic Chaos Crawler benchmark currently
validates the observation-to-CPU-eigenpair boundary; it does not claim live
HTTP ingestion, remote numerical execution or physical GPU/NPU qualification.

The detailed contract, ownership table, prohibited coupling, test strategy and
recommended evolution sequence are maintained in
[YuKKi crawler interoperability](YUKKI_CRAWLER_INTEROPERABILITY.md) and the
[YuKKi-OS crawler systems boundary guide](https://github.com/rakshas-oss/YuKKi-OS/blob/main/docs/CRAWLER_SYSTEMS_BOUNDARIES.md).


## Optional SYCL runtime adapter

The optional DPC++/SYCL adapter is enabled with `-DENABLE_SYCL=ON` using a
C++ compiler/linker that supports `-fsycl` (for example Intel oneAPI DPC++).
It is off by default and is not required by CPU-only, CUDA, QNN HTP or
Ethos-U85 builds.

The first runtime slice enumerates SYCL GPU devices without vendor matching,
creates a context-local queue, allocates device USM through an owning
`SyclBuffer`, and implements FP64 vector addition. Buffers expose opaque
native handles and an explicit owner token; callers must keep each buffer
alive through execution. Transfers are explicit through the buffer's
`write` and `read` methods. The invocation path does not stage host pointers,
create a broker hop, or silently reinterpret CUDA allocations as SYCL USM.

Build and test with:

```sh
cmake -S . -B build-sycl -DENABLE_SYCL=ON -DENABLE_CUDA=OFF -DBUILD_TESTING=ON
cmake --build build-sycl --target sycl_backend_test
ctest --test-dir build-sycl -R '^sycl_backend_test$' --output-on-failure
```

The device test skips with code 77 when no SYCL GPU is present. A passing test
validates execution on the discovered device, not cross-vendor coverage or
performance parity. CSR SpMV, reductions, Lanczos integration, CPU SYCL devices and oneMath
are not claimed by this first adapter. The local YuKKi-OS placement-hint
contract is described below; it does not automatically connect a remote
scheduler or broker to this backend.


## YuKKi-OS placement hints for SYCL

The SYCL adapter accepts a local `SyclPlacementRequest` so YuKKi-OS can pass
an optional preferred SYCL device ordinal, a preferred host NUMA node, and a
minimum total device-memory capacity requirement. The adapter filters to
devices that support the FP64 vector kernel and device USM, then checks the
reported total device-memory capacity before selecting a device. This is a
capacity check, not a claim about currently free VRAM.

Device preference reports `honored` only when the requested ordinal is
eligible and selected; otherwise the adapter reports `fallback`. A missing
preference is not represented as honored. The selected ordinal and reported
total memory are returned as telemetry.

Portable SYCL does not standardize mapping an accelerator to a host NUMA node
or enforcing host-memory affinity. Therefore a preferred NUMA node is always
reported as `fallback` by this adapter, and a mandatory NUMA request is
rejected with `backend_unavailable`. YuKKi-OS must preserve these outcomes;
it must not translate a successful device selection into an honored NUMA
placement. A future platform-specific extension may improve this only when it
can verify the actual device/host-memory relationship.

This is a direct local API, not a broker hop, scheduler, or wire-protocol
extension. It does not add hidden queue-pressure estimates or claim free-memory
telemetry. The existing CUDA and NPU paths are unaffected.


## Separation from brokered WASM execution

The optional SYCL backend does not replace, intercept, or become a dependency
of brokered WASM execution. `broker_service` continues to own the authenticated
WASM handoff receiver, bounded handoff executor, Wasmtime composition runtime,
and worker supervision when their respective build options are enabled.
`math_fabric` owns the optional SYCL device backend. The SYCL placement API is
a local backend-selection contract; it does not add SYCL types to the WASM
ABI, alter WSM1/BRK2 framing, route guest linear memory into device USM, or
change broker worker admission.

A WASM module therefore continues to execute through its existing Wasmtime
runtime and broker supervision path regardless of whether SYCL is disabled.
A future WASM-to-SYCL compute bridge would require an explicit guest ABI,
buffer ownership/lifetime rules, cancellation and quota integration, and
conformance tests; it is not implied by enabling `ENABLE_SYCL`.
