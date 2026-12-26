// SPDX-License-Identifier: MIT
//! Incremental Rust implementation of the portable Overhauled core.
//! Native accelerator and platform bindings remain in the existing runtime.
#![deny(unsafe_op_in_unsafe_fn)]

pub mod admission;
pub mod ffi;
pub mod lanczos;
pub mod math;
pub mod media;
pub mod media_ffi;
pub mod nxr1;
pub mod portable_ffi;
pub mod scheduling;
pub mod sparse;
pub mod stats;
pub mod wire;
