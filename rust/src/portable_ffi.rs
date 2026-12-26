// SPDX-License-Identifier: MIT
//! Experimental C ABI for the portable data plane. Every raw pointer
//! originates in a caller-owned native object; device pointers are excluded.

use crate::{admission::Budget, math, nxr1, stats};
use std::{mem, ptr, slice};

pub(crate) fn valid<T>(p: *const T, n: usize) -> bool {
    if n == 0 {
        return true;
    }
    if p.is_null() || !p.is_aligned() {
        return false;
    }
    n.checked_mul(mem::size_of::<T>())
        .filter(|&bytes| bytes <= isize::MAX as usize)
        .and_then(|bytes| (p as usize).checked_add(bytes))
        .is_some()
}

fn overlaps<T>(a: *const T, b: *const T, n: usize) -> bool {
    if n == 0 {
        return false;
    }
    // Call only after valid() has established representable endpoints.
    let bytes = n * mem::size_of::<T>();
    let a = a as usize;
    let b = b as usize;
    a < b + bytes && b < a + bytes
}

pub(crate) unsafe fn read<'a, T>(p: *const T, n: usize) -> &'a [T] {
    if n == 0 {
        &[]
    } else {
        // SAFETY: caller validated range and guarantees initialized storage.
        unsafe { slice::from_raw_parts(p, n) }
    }
}

unsafe fn write<'a, T>(p: *mut T, n: usize) -> &'a mut [T] {
    if n == 0 {
        &mut []
    } else {
        // SAFETY: caller validated range and exclusive initialized storage.
        unsafe { slice::from_raw_parts_mut(p, n) }
    }
}

fn status(result: Result<(), math::Status>) -> u8 {
    result.err().unwrap_or(math::Status::Ok) as u8
}

/// Construct one broker-owned budget. A null result indicates invalid limits.
#[no_mangle]
pub extern "C" fn overhauled_core_budget_new_v1(requests: usize, bytes: usize) -> *mut Budget {
    Budget::new(requests, bytes).map_or(ptr::null_mut(), |b| Box::into_raw(Box::new(b)))
}

/// # Safety
/// Handle must be a live budget returned by budget_new, and owner must ensure
/// no outstanding charges or concurrent calls remain before destruction.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_budget_drop_v1(budget: *mut Budget) {
    if !budget.is_null() {
        // SAFETY: ownership and quiescence are guaranteed by native owner.
        drop(unsafe { Box::from_raw(budget) });
    }
}

/// # Safety
/// Handle must remain live throughout this call. Successful reservations
/// must be released exactly once with the same charge.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_budget_acquire_v1(
    budget: *const Budget,
    bytes: usize,
) -> bool {
    // SAFETY: native owner retains the handle.
    unsafe { budget.as_ref() }.is_some_and(|b| b.acquire_charge(bytes))
}

/// # Safety
/// Handle must be live; a matching successful reservation must exist.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_budget_release_v1(budget: *const Budget, bytes: usize) {
    // SAFETY: caller owns one matching successful reservation.
    if let Some(b) = unsafe { budget.as_ref() } {
        b.release_charge(bytes);
    }
}

/// Allocation-free host vector execution. Exact in-place aliases are valid;
/// partial output overlap is rejected before Rust references are constructed.
///
/// # Safety
/// Nonempty input buffers must be readable/initialized and the output writable.
/// Only exact aliases are supported. No concurrent access may race writes.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_binary_v1(
    op: u8,
    lhs: *const f64,
    lhs_len: usize,
    rhs: *const f64,
    rhs_len: usize,
    out: *mut f64,
    out_len: usize,
) -> u8 {
    use math::{BinaryOperation as Op, Status};
    if lhs_len != rhs_len || lhs_len != out_len {
        return Status::SizeMismatch as u8;
    }
    let n = lhs_len;
    if !valid(lhs, n) || !valid(rhs, n) || !valid(out, n) {
        return Status::InvalidArgument as u8;
    }
    let l_alias = ptr::eq(lhs, out);
    let r_alias = ptr::eq(rhs, out);
    if (!l_alias && overlaps(lhs, out, n)) || (!r_alias && overlaps(rhs, out, n)) {
        return Status::InvalidArgument as u8;
    }
    let op = match op {
        0 => Op::Add,
        1 => Op::Subtract,
        2 => Op::Hadamard,
        _ => return Status::InvalidArgument as u8,
    };
    // SAFETY: ranges are validated and output overlap is resolved by using
    // exactly one mutable reference in each exact-alias case.
    let result = unsafe {
        if l_alias && r_alias {
            math::binary_in_place_self(op, write(out, n))
        } else if l_alias {
            math::binary_in_place_left(op, write(out, n), read(rhs, n))
        } else if r_alias {
            math::binary_in_place_right(op, read(lhs, n), write(out, n))
        } else {
            math::binary_uninit(op, read(lhs, n), read(rhs, n), write(out.cast(), n))
        }
    };
    status(result)
}

/// # Safety
/// Nonempty input must be initialized and output writable, with exclusive
/// writable output unless the exact input pointer aliases it.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_scale_v1(
    input: *const f64,
    len: usize,
    factor: f64,
    out: *mut f64,
    out_len: usize,
) -> u8 {
    use math::Status;
    if len != out_len {
        return Status::SizeMismatch as u8;
    }
    if !valid(input, len) || !valid(out, len) {
        return Status::InvalidArgument as u8;
    }
    let alias = ptr::eq(input, out);
    if !alias && overlaps(input, out, len) {
        return Status::InvalidArgument as u8;
    }
    // SAFETY: ranges are valid and exact aliases use the in-place API.
    status(unsafe {
        if alias {
            math::scale_in_place(write(out, len), factor)
        } else {
            math::scale_uninit(read(input, len), factor, write(out.cast(), len))
        }
    })
}

/// # Safety
/// Input must be readable initialized storage; result must be writable.
/// Result may alias an input element, but is written only after all reads.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_norm_v1(
    input: *const f64,
    len: usize,
    result: *mut f64,
) -> u8 {
    if !valid(input, len) || !valid(result, 1) {
        return math::Status::InvalidArgument as u8;
    }
    // SAFETY: input range is valid until computation completes.
    let norm = unsafe { math::norm_l2(read(input, len)) };
    match norm {
        Ok(value) => {
            // SAFETY: output is valid, and the borrowed input is no longer used.
            unsafe { result.write(value) };
            math::Status::Ok as u8
        }
        Err(e) => e as u8,
    }
}

/// # Safety
/// Frame bytes must be valid immutable storage, output must be writable and
/// nonoverlapping. The result contains no borrowed pointers.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_nxr_decode_v1(
    body: *const u8,
    len: usize,
    max_payload: usize,
    out: *mut nxr1::Fields,
) -> u32 {
    if !valid(body, len) || !valid(out, 1) {
        return nxr1::Error::Output as u32;
    }
    // SAFETY: the caller provides a valid non-overlapping frame and result.
    match unsafe { nxr1::decode(read(body, len), max_payload) } {
        Ok((fields, _)) => {
            unsafe { out.write(fields) };
            0
        }
        Err(e) => e as u32,
    }
}

/// # Safety
/// Fields must point to an initialized field record. Output must be
/// writable for 81 bytes and not overlap the fields.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_nxr_header_v1(
    fields: *const nxr1::Fields,
    len: usize,
    max_payload: usize,
    out: *mut u8,
) -> u32 {
    if !valid(fields, 1) || !valid(out, nxr1::HEADER_BYTES) {
        return nxr1::Error::Output as u32;
    }
    // SAFETY: caller provides initialized fields and a separate output region.
    match nxr1::encode_header(unsafe { &*fields }, len, max_payload) {
        Ok(header) => {
            unsafe { ptr::copy_nonoverlapping(header.as_ptr(), out, header.len()) };
            0
        }
        Err(e) => e as u32,
    }
}

/// # Safety
/// The native object must provide the exact repr(C) pair layout, initialized
/// storage for 1024 pairs, and 32 initialized, non-overlapping input doubles.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_stats_observe_v1(
    dimensions: usize,
    pairs: *mut [stats::Pair; stats::PAIRS],
    values: *const [f64; stats::MAX_DIMENSIONS],
    mask: u32,
) -> bool {
    if !valid(pairs, 1) || !valid(values, 1) {
        return false;
    }
    // SAFETY: layout, validity, exclusive access and disjoint input are required.
    unsafe { stats::observe(dimensions, &mut *pairs, &*values, mask) }
}

/// # Safety
/// Both objects must provide initialized 1024-record repr(C) pair arrays.
/// They must not overlap; exact self-merge is rejected.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_stats_merge_v1(
    dimensions: usize,
    target: *mut [stats::Pair; stats::PAIRS],
    other_dimensions: usize,
    other: *const [stats::Pair; stats::PAIRS],
) -> bool {
    if !valid(target, 1) || !valid(other, 1) || overlaps(target, other, 1) {
        return false;
    }
    // SAFETY: caller guarantees live arrays and exclusive, disjoint target.
    unsafe { stats::merge(dimensions, &mut *target, other_dimensions, &*other) }
}

/// # Safety
/// All four arrays must be initialized, live and mutually disjoint; output
/// arrays must be exclusively writable and contain exactly 1024 elements.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_stats_snapshot_v1(
    dimensions: usize,
    pairs: *const [stats::Pair; stats::PAIRS],
    counts: *mut [u64; stats::PAIRS],
    covariance: *mut [f64; stats::PAIRS],
    correlation: *mut [f64; stats::PAIRS],
) {
    if !valid(pairs, 1) || !valid(counts, 1) || !valid(covariance, 1) || !valid(correlation, 1) {
        return;
    }
    // SAFETY: validity, layout and disjoint ownership are caller obligations.
    unsafe {
        stats::snapshot(
            dimensions,
            &*pairs,
            &mut *counts,
            &mut *covariance,
            &mut *correlation,
        )
    };
}

#[repr(C)]
pub struct CsrView {
    pub offsets: *const usize,
    pub indices: *const u32,
    pub values: *const f64,
    pub rows: usize,
    pub columns: usize,
    pub nonzeros: usize,
}

/// # Safety
/// Matrix arrays must be live immutable host allocations matching the specified
/// counts. No execution or allocation is performed.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_validate_csr_v1(
    view: CsrView,
    symmetric: bool,
    tolerance: f64,
) -> u8 {
    use crate::sparse::{self, Csr, Status};
    if view.rows == 0
        || view.columns == 0
        || view.rows > sparse::MAX_ROWS
        || view.columns > sparse::MAX_ROWS
        || view.nonzeros > sparse::MAX_NONZEROS
        || !valid(view.offsets, view.rows + 1)
        || !valid(view.indices, view.nonzeros)
        || !valid(view.values, view.nonzeros)
    {
        return Status::InvalidArgument as u8;
    }
    // SAFETY: bounds and representability checked; live immutable arrays are
    // a caller obligation. No Rust reference to device memory is permitted.
    let matrix = unsafe {
        Csr {
            rows: view.rows,
            columns: view.columns,
            offsets: read(view.offsets, view.rows + 1),
            indices: read(view.indices, view.nonzeros),
            values: read(view.values, view.nonzeros),
        }
    };
    sparse::validate(&matrix, symmetric, tolerance) as u8
}

/// # Safety
/// Nodes must be a live immutable array of `count` node IDs. No allocation,
/// device selection or physical NUMA placement occurs.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_select_domain_v1(
    nodes: *const u32,
    count: usize,
    key: u64,
    has_preferred: bool,
    preferred: u32,
) -> usize {
    if !valid(nodes, count) {
        return usize::MAX;
    }
    // SAFETY: caller guarantees valid immutable topology cache.
    crate::scheduling::select_domain(
        unsafe { read(nodes, count) },
        key,
        has_preferred.then_some(preferred),
    )
    .unwrap_or(usize::MAX)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::MaybeUninit;

    #[test]
    fn native_vector_uninitialized_output_and_exact_alias() {
        let a = [2.0, 3.0];
        let b = [4.0, 5.0];
        let mut out = [MaybeUninit::<f64>::uninit(); 2];
        // SAFETY: arrays are disjoint, live and correctly sized; the output
        // storage is intentionally uninitialized.
        assert_eq!(
            unsafe {
                overhauled_core_binary_v1(
                    0,
                    a.as_ptr(),
                    2,
                    b.as_ptr(),
                    2,
                    out.as_mut_ptr().cast(),
                    2,
                )
            },
            0
        );
        // SAFETY: success guarantees that both output elements were initialized.
        let result = out.map(|v| unsafe { v.assume_init() });
        assert_eq!(result, [6.0, 8.0]);

        let mut alias = [3.0, 4.0];
        let ptr = alias.as_mut_ptr();
        // SAFETY: exact alias is supported; no other references race the call.
        assert_eq!(unsafe { overhauled_core_scale_v1(ptr, 2, 2.0, ptr, 2) }, 0);
        assert_eq!(alias, [6.0, 8.0]);
    }

    #[test]
    fn budget_native_owner_preserves_charge_until_completion() {
        let budget = overhauled_core_budget_new_v1(2, 10);
        assert!(!budget.is_null());
        // SAFETY: the test owns the handle and pairs all successful charges.
        unsafe {
            assert!(overhauled_core_budget_acquire_v1(budget, 9));
            assert!(!overhauled_core_budget_acquire_v1(budget, 2));
            assert!(overhauled_core_budget_acquire_v1(budget, 1));
            assert!(!overhauled_core_budget_acquire_v1(budget, 0));
            overhauled_core_budget_release_v1(budget, 9);
            assert!(overhauled_core_budget_acquire_v1(budget, 9));
            overhauled_core_budget_release_v1(budget, 9);
            overhauled_core_budget_release_v1(budget, 1);
            overhauled_core_budget_drop_v1(budget);
        }
    }
}
