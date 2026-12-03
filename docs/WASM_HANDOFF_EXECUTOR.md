# Bounded WASM handoff execution lane

`WasmHandoffExecutor` provides a dedicated execution lane for deployment-control work. It is deliberately separate from the broker and crawler schedulers: enabling it does not route ordinary BRK, crawler, NXR1, MED1, or stream traffic through the handoff queue.

## Performance and isolation contract

- Submission is non-blocking. A full queue rejects work immediately; it never makes a broker or crawler producer wait for a deployment slot.
- Both queued task count and caller-accounted retained bytes are bounded. Retained-byte accounting includes queued and currently executing tasks, and is released only when a task finishes. Oversized requests are rejected before enqueue.
- A fixed worker count processes accepted tasks. Task exceptions are contained and do not terminate the worker pool.
- Destruction stops admission, drains already accepted work, and joins workers.
- The queue lock protects only admission and dequeue/accounting. Task execution occurs outside the lock.
- The byte budget covers only the byte cost supplied by the caller. Integrators must account for retained request/artifact buffers accurately and must separately bound parser, TLS, socket, and staged-artifact memory.

## Integration boundary

This component is a scheduling primitive, not an HTTP server, TLS listener, JSON parser, or certificate authorization layer. It does not itself establish end-to-end mTLS or activate untrusted artifacts. A future transport adapter must authenticate the connection and validate request framing before submitting bounded work here. Activation must still fail closed unless the runtime's required isolation is available.

## Tuning

Choose worker count from measured CPU headroom, not hardware thread count alone. Set task and byte ceilings from an explicit memory budget. Benchmark broker and crawler p50/p99 latency with the handoff lane idle, saturated, and under rejected-load conditions. Do not claim zero overhead: the lane has its own worker threads and short admission lock, but no shared queue or task execution on broker/crawler workers.
