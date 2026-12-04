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

This component remains a scheduling primitive, not an HTTP server, TLS listener, JSON parser or certificate authorization layer. The optional `ENABLE_WASM_HANDOFF_HTTP` adapter is the current network integration: it authenticates TLS 1.3 client certificates, enforces certificate-to-tenant/sender binding, validates bounded endpoint-specific request bodies, and then submits receiver work through this executor. Other embedders must provide equivalent authentication and framing checks before submission.

The executor does not create an OS sandbox or a durable deployment store. The standalone Linux `wasm_handoff_httpd` bootstrap has no runtime activation callback; activation remains unavailable there until an independently configured runtime bridge is supplied. See [mTLS HTTPS ingress](WASM_HANDOFF_MTLS_HTTP.md) for the transport contract.

## Tuning

Choose worker count from measured CPU headroom, not hardware thread count alone. Set task and byte ceilings from an explicit memory budget. Benchmark broker and crawler p50/p99 latency with the handoff lane idle, saturated, and under rejected-load conditions. Do not claim zero overhead: the lane has its own worker threads and short admission lock, but no shared queue or task execution on broker/crawler workers.
