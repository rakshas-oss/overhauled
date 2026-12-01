# Execution latency isolation

## Scope

The handoff receiver is an optional deployment API. Its work must not block
ordinary BRK1/BRK2 broker service, native scheduling, stream ingestion or
crawler/browser event delivery. These are soft-real-time isolation goals, not
a hard-real-time claim.

## Admission and activation serialization

- Prepare admission continues to reserve bounded session slots and staged
  bytes before allocating artifact receivers.
- Session, artifact, chunk, message-rate and ingress-byte ceilings remain
  authoritative.
- Activation uses a non-blocking mutex acquisition. If another activation is
  already validating/promoting a release, the new request returns
  `activation_busy` instead of waiting behind arbitrary runtime work.
- Validation and promotion run outside the session-map mutex. The session is
  marked validating before callbacks start; concurrent chunk/activation
  mutation is rejected.
- On failure, the staged session and its byte reservation are released. The
  previous active release remains authoritative.

## Deadline-aware callbacks

`HandoffPolicy` defaults to strict deadline-aware callbacks:

- `callback_timeout_ms` defaults to 30,000 ms and is bounded to
  1..=3,600,000 ms.
- `module_validator_until` and `activate_release_until` receive the same
  monotonic `steady_clock` deadline for the validation/promotion phase.
- Strict mode rejects a policy that supplies only legacy callbacks.
- The runtime bridge checks the deadline between module compilations and again
  while holding the publication lock immediately before atomically promoting
  the staged runtime.
- Legacy callbacks are available only when an operator explicitly disables
  `require_deadline_aware_callbacks`; they do not provide a wall-clock bound.

The receiver cannot forcibly terminate arbitrary C++ callbacks. A callback
must cooperate with the supplied deadline. The current Wasmtime bridge checks
between compile operations, but a single Wasmtime compile call is not
preempted by this API. Artifact size/module-count ceilings bound input volume;
a hard wall-clock kill boundary for hostile compilation requires a separately
supervised worker process (or a runtime engine interruption facility proven to
interrupt compilation). Do not claim hard preemption or multi-tenant isolation.

The callback must preserve atomicity: it may publish a new runtime only after
all validation/compilation succeeds and while the deadline remains valid. It
must leave the prior active runtime untouched on every failure. The receiver
does not turn a successful atomic promotion into a reported failure merely
because receipt bookkeeping crosses the deadline after the commit point.

## Queue and worker isolation

- Do not run handoff validation on broker listener or native scheduling
  threads.
- Any transport adapter must use bounded I/O workers and finite socket
  connect/read/write deadlines.
- Use bounded admission rather than unbounded waiting or thread creation.
- Saturation returns an explicit busy/limit error; callers may retry with
  jitter and a fresh request/nonce after backoff.
- Cancellation is cooperative; running compile work must not be described as
  preemptible unless the configured engine/process path proves it.

## Required tests

1. Concurrent activation: a second activation returns `activation_busy`
   without waiting for the first callback.
2. Expired callback deadline is rejected before validation or promotion.
3. Validation deadline exhaustion discards staged bytes and preserves the
   previous active release.
4. Activation callback checks deadline immediately before publication.
5. Callback exceptions and false returns release session/staged-byte
   reservations.
6. Session, staged-byte, message-rate and ingress-byte saturation remain
   bounded and fail explicitly.
7. A slow/blocked adapter cannot consume broker listener or scheduler workers.
8. CPU-only build, receiver tests and existing broker/protocol tests remain
   green.

Run the receiver tests with
`cmake -S . -B build -DENABLE_WASM_HANDOFF=ON -DENABLE_CUDA=OFF`,
`cmake --build build --target wasm_handoff_receiver_test --parallel 2`,
and
`ctest --test-dir build --output-on-failure --timeout 180 -R wasm_handoff_receiver_test`.


## Supervised worker implementation status

Overhauled now provides an opt-in-runtime WasmWorkerSupervisor process
runner. It starts a configured operator-owned executable directly (never via a
shell), admits at most the configured number of concurrent jobs, and rejects
saturation immediately with the busy error. Each job has bounded stdin/stdout,
address-space, CPU-time and monotonic wall-time budgets. On timeout or output
overflow the supervisor kills the worker process group and reaps the child.
The runner is synchronous, so callers must invoke it only from a dedicated
bounded deployment executor, never from broker listener, crawler, or native
scheduler threads.

The current runner is a process-isolation primitive, not yet a complete WASM
sandbox or a drop-in replacement for the in-process Wasmtime runtime bridge.
It does not yet impose filesystem/network namespaces, seccomp policy, UID/GID
dropping, or Windows Job Object limits. The runtime bridge still needs a
separate worker-service protocol and activation/publication integration before
hard isolation can be claimed for actual artifact compilation. Until that
integration is complete, the in-process Wasmtime bridge retains the cooperative
deadline limitation described above. Do not enable this runner with an
untrusted executable path or expose executable/argument selection to requests.
