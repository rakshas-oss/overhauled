// SPDX-License-Identifier: MIT
//! Portable allocation-free Math Fabric vector kernels and capability selection.
//! Extended-precision dot/matrix/sparse accumulation stays native until
//! platform-specific numerical parity is qualified.

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Status {
    Ok = 0,
    InvalidArgument = 1,
    SizeMismatch = 2,
    ShapeMismatch = 3,
    NumericOverflow = 4,
    BackendUnavailable = 5,
}

type Result<T> = std::result::Result<T, Status>;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BinaryOperation {
    Add,
    Subtract,
    Hadamard,
}

impl BinaryOperation {
    fn apply(self, a: f64, b: f64) -> f64 {
        match self {
            Self::Add => a + b,
            Self::Subtract => a - b,
            Self::Hadamard => a * b,
        }
    }
}

fn finite(values: &[f64]) -> Result<()> {
    if values.iter().all(|x| x.is_finite()) {
        Ok(())
    } else {
        Err(Status::InvalidArgument)
    }
}

fn validate_pair(lhs: &[f64], rhs: &[f64], len: usize) -> Result<()> {
    if lhs.len() != rhs.len() || lhs.len() != len {
        return Err(Status::SizeMismatch);
    }
    finite(lhs)?;
    finite(rhs)
}

pub fn binary(op: BinaryOperation, lhs: &[f64], rhs: &[f64], output: &mut [f64]) -> Result<()> {
    validate_pair(lhs, rhs, output.len())?;
    // Two passes retain the original failure-atomic behavior without a buffer.
    if lhs
        .iter()
        .zip(rhs)
        .any(|(&a, &b)| !op.apply(a, b).is_finite())
    {
        return Err(Status::NumericOverflow);
    }
    for ((dst, &a), &b) in output.iter_mut().zip(lhs).zip(rhs) {
        *dst = op.apply(a, b);
    }
    Ok(())
}

/// FFI-compatible output can be uninitialized caller storage.
pub(crate) fn binary_uninit(
    op: BinaryOperation,
    lhs: &[f64],
    rhs: &[f64],
    output: &mut [std::mem::MaybeUninit<f64>],
) -> Result<()> {
    validate_pair(lhs, rhs, output.len())?;
    if lhs
        .iter()
        .zip(rhs)
        .any(|(&a, &b)| !op.apply(a, b).is_finite())
    {
        return Err(Status::NumericOverflow);
    }
    for ((dst, &a), &b) in output.iter_mut().zip(lhs).zip(rhs) {
        dst.write(op.apply(a, b));
    }
    Ok(())
}

/// Exact output/lhs alias; safe Rust rejects partial overlap.
pub fn binary_in_place_left(op: BinaryOperation, lhs: &mut [f64], rhs: &[f64]) -> Result<()> {
    validate_pair(lhs, rhs, lhs.len())?;
    if lhs
        .iter()
        .zip(rhs)
        .any(|(&a, &b)| !op.apply(a, b).is_finite())
    {
        return Err(Status::NumericOverflow);
    }
    for (a, &b) in lhs.iter_mut().zip(rhs) {
        *a = op.apply(*a, b);
    }
    Ok(())
}

/// Exact output/rhs alias; subtraction retains lhs-rhs order.
pub fn binary_in_place_right(op: BinaryOperation, lhs: &[f64], rhs: &mut [f64]) -> Result<()> {
    validate_pair(lhs, rhs, rhs.len())?;
    if lhs
        .iter()
        .zip(rhs.iter())
        .any(|(&a, &b)| !op.apply(a, b).is_finite())
    {
        return Err(Status::NumericOverflow);
    }
    for (&a, b) in lhs.iter().zip(rhs) {
        *b = op.apply(a, *b);
    }
    Ok(())
}

/// Both inputs and the output refer to the same vector.
pub fn binary_in_place_self(op: BinaryOperation, values: &mut [f64]) -> Result<()> {
    finite(values)?;
    if values.iter().any(|&a| !op.apply(a, a).is_finite()) {
        return Err(Status::NumericOverflow);
    }
    for a in values {
        *a = op.apply(*a, *a);
    }
    Ok(())
}

fn validate_scale(input: &[f64], factor: f64) -> Result<()> {
    finite(input)?;
    if !factor.is_finite() {
        return Err(Status::InvalidArgument);
    }
    if input.iter().any(|&a| !(a * factor).is_finite()) {
        return Err(Status::NumericOverflow);
    }
    Ok(())
}

pub fn scale(input: &[f64], factor: f64, output: &mut [f64]) -> Result<()> {
    if input.len() != output.len() {
        return Err(Status::SizeMismatch);
    }
    validate_scale(input, factor)?;
    for (dst, &a) in output.iter_mut().zip(input) {
        *dst = a * factor;
    }
    Ok(())
}

pub(crate) fn scale_uninit(
    input: &[f64],
    factor: f64,
    output: &mut [std::mem::MaybeUninit<f64>],
) -> Result<()> {
    if input.len() != output.len() {
        return Err(Status::SizeMismatch);
    }
    validate_scale(input, factor)?;
    for (dst, &a) in output.iter_mut().zip(input) {
        dst.write(a * factor);
    }
    Ok(())
}

pub fn scale_in_place(input: &mut [f64], factor: f64) -> Result<()> {
    validate_scale(input, factor)?;
    for a in input {
        *a *= factor;
    }
    Ok(())
}

pub fn norm_l2(input: &[f64]) -> Result<f64> {
    finite(input)?;
    let norm = input.iter().fold(0.0_f64, |acc, &a| acc.hypot(a));
    if norm.is_finite() {
        Ok(norm)
    } else {
        Err(Status::NumericOverflow)
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum BackendKind {
    Cpu,
    Cuda,
    Sycl,
    TensorRt,
    Qnn,
    EthosU85,
    Wasm,
    Custom,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Operation {
    VectorAdd,
    VectorSubtract,
    Hadamard,
    VectorScale,
    Dot,
    NormL2,
    Matmul,
    Custom,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum ScalarType {
    F32,
    F64,
    I8,
    U8,
    I16,
    U16,
    I32,
    U32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum MemoryDomain {
    Host,
    PinnedHost,
    CudaDevice,
    AcceleratorDevice,
    WasmLinearMemory,
    Shared,
}

impl MemoryDomain {
    pub const fn bit(self) -> u32 {
        1 << self as u8
    }
}

#[derive(Clone, Copy, Debug)]
pub struct Descriptor {
    pub kind: BackendKind,
    pub operations: u32,
    pub scalar_types: u32,
    pub memory_domains: u32,
    pub minimum_alignment: usize,
    pub strided_tensors: bool,
    pub asynchronous_execution: bool,
    pub peer_memory: bool,
    pub mixed_memory_domains: bool,
}

#[derive(Clone, Copy, Debug)]
pub struct BackendRequest {
    pub operation: Operation,
    pub scalar_type: ScalarType,
    pub required_memory_domains: u32,
    pub provided_alignment: usize,
    pub needs_strides: bool,
    pub needs_async: bool,
    pub needs_peer_memory: bool,
    pub needs_mixed_memory_domains: bool,
    pub preferred_kind: Option<BackendKind>,
    pub require_preferred_kind: bool,
}

fn matches(caps: &Descriptor, req: &BackendRequest) -> bool {
    caps.operations & (1 << req.operation as u8) != 0
        && caps.scalar_types & (1 << req.scalar_type as u8) != 0
        && caps.memory_domains & req.required_memory_domains == req.required_memory_domains
        && caps.minimum_alignment <= req.provided_alignment
        && (!req.needs_strides || caps.strided_tensors)
        && (!req.needs_async || caps.asynchronous_execution)
        && (!req.needs_peer_memory || caps.peer_memory)
        && (!req.needs_mixed_memory_domains || caps.mixed_memory_domains)
}

/// Select a caller-owned descriptor by registry order. No allocation,
/// implicit copy, device migration, or backend creation occurs here.
pub fn select_backend(registry: &[Descriptor], req: &BackendRequest) -> Result<usize> {
    if req.require_preferred_kind && req.preferred_kind.is_none() {
        return Err(Status::InvalidArgument);
    }
    if let Some(kind) = req.preferred_kind {
        if let Some(index) = registry
            .iter()
            .position(|caps| caps.kind == kind && matches(caps, req))
        {
            return Ok(index);
        }
        if req.require_preferred_kind {
            return Err(Status::BackendUnavailable);
        }
    }
    registry
        .iter()
        .position(|caps| matches(caps, req))
        .ok_or(Status::BackendUnavailable)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn vector_failure_is_atomic() {
        let mut output = [9.0, 9.0];
        assert_eq!(
            binary(
                BinaryOperation::Add,
                &[1.0, f64::MAX],
                &[2.0, f64::MAX],
                &mut output
            ),
            Err(Status::NumericOverflow)
        );
        assert_eq!(output, [9.0, 9.0]);
        assert_eq!(
            scale(&[f64::NAN, 1.0], 2.0, &mut output),
            Err(Status::InvalidArgument)
        );
        assert_eq!(output, [9.0, 9.0]);
        assert_eq!(norm_l2(&[3.0, 4.0]), Ok(5.0));
    }

    #[test]
    fn exact_in_place_aliases() {
        let mut a = [8.0, 5.0];
        binary_in_place_left(BinaryOperation::Subtract, &mut a, &[3.0, 7.0]).unwrap();
        assert_eq!(a, [5.0, -2.0]);
        binary_in_place_right(BinaryOperation::Subtract, &[9.0, 2.0], &mut a).unwrap();
        assert_eq!(a, [4.0, 4.0]);
        binary_in_place_self(BinaryOperation::Hadamard, &mut a).unwrap();
        scale_in_place(&mut a, 0.5).unwrap();
        assert_eq!(a, [8.0, 8.0]);
    }

    #[test]
    fn strict_backend_selection_never_stages() {
        let cpu = Descriptor {
            kind: BackendKind::Cpu,
            operations: 1,
            scalar_types: 1 << ScalarType::F64 as u8,
            memory_domains: MemoryDomain::Host.bit(),
            minimum_alignment: 8,
            strided_tensors: false,
            asynchronous_execution: false,
            peer_memory: false,
            mixed_memory_domains: false,
        };
        let cuda = Descriptor {
            kind: BackendKind::Cuda,
            memory_domains: MemoryDomain::CudaDevice.bit(),
            ..cpu
        };
        let mut req = BackendRequest {
            operation: Operation::VectorAdd,
            scalar_type: ScalarType::F64,
            required_memory_domains: MemoryDomain::CudaDevice.bit(),
            provided_alignment: 8,
            needs_strides: false,
            needs_async: false,
            needs_peer_memory: false,
            needs_mixed_memory_domains: false,
            preferred_kind: Some(BackendKind::Cuda),
            require_preferred_kind: true,
        };
        assert_eq!(select_backend(&[cpu, cuda], &req), Ok(1));
        req.required_memory_domains = MemoryDomain::Host.bit();
        assert_eq!(
            select_backend(&[cpu, cuda], &req),
            Err(Status::BackendUnavailable)
        );
        req.require_preferred_kind = false;
        assert_eq!(select_backend(&[cpu, cuda], &req), Ok(0));
    }
}
