# Overhauled Rust core (experimental)

A Rust implementation of selected portable runtime primitives. The opt-in
Linux bridge can execute BRK and NXR1 decoding, NXR1 encoding, broker
admission, vector operations, statistics, CSR validation, CPU-group routing
and selected media codecs through the
existing C++ interfaces. Run
`cargo test --locked` from this directory. No external crate dependencies
are needed. The production release is not yet a Rust runtime.

See [migration scope and parity gates](../docs/RUST_MIGRATION.md) for the
Linux C++ bridge, current limitations and the complete source inventory.

The optional portable runtime also executes the bounded projected Jacobi eigensolver in Rust; native Lanczos orchestration and extended-precision reductions remain in C++.
