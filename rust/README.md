# Overhauled Rust core (experimental)

A Rust implementation of selected portable runtime primitives. The opt-in
Linux bridge can execute BRK and NXR1 decoding, NXR1 encoding, broker
admission, vector operations, statistics, CSR validation, CPU-group routing
and selected media codecs through the
existing C++ interfaces. Run
`cargo test --locked` from this directory. No external crate dependencies
are needed. The production release is not yet a Rust runtime.

Latest published source release: Overhauled [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0). This internal crate remains version 0.1.0 with `publish = false`. It is not a separately supported crate or stable public C ABI. CMake integration requires native Linux static broker builds and both Rust runtime options are OFF by default.

See [migration scope and parity gates](../docs/RUST_MIGRATION.md) for the
Linux C++ bridge, current limitations and the complete source inventory.

The optional portable runtime also executes the bounded CPU Lanczos recurrence, projected Jacobi eigensolver and residual evaluation in Rust; native dot and SpMV callbacks preserve the reference extended-precision reductions. The C++ entry point still validates CSR, workspace bounds and disjoint buffers.
