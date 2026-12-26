// SPDX-License-Identifier: MIT
//! Experimental C ABI for differential validation against the C++ runtime.

use crate::wire::{decode_brk1_request, decode_brk2_request, Limits, Request};
use std::ptr;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Span {
    pub data: *const u8,
    pub len: usize,
}

impl From<&[u8]> for Span {
    fn from(value: &[u8]) -> Self {
        Self {
            data: value.as_ptr(),
            len: value.len(),
        }
    }
}

const DEVICE: u32 = 1 << 0;
const WORKER: u32 = 1 << 1;
const AFFINITY: u32 = 1 << 2;
const NUMA: u32 = 1 << 3;
const DEADLINE: u32 = 1 << 4;
const PLACEMENT: u32 = 1 << 5;
const PLACEMENT_NODE: u32 = 1 << 6;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct RequestView {
    pub task_id: Span,
    pub source: Span,
    pub destination: Span,
    pub kind: Span,
    pub payload: Span,
    pub device_preference: Span,
    pub request_id: u64,
    pub spatial_affinity_key: u64,
    pub deadline_unix_ns: u64,
    pub placement_max_bytes: u64,
    pub timeout_ms: u32,
    pub preferred_numa_node: u32,
    pub placement_numa_node: u32,
    pub present: u32,
    pub priority: u8,
    pub worker_class: u8,
    pub placement_mode: u8,
    pub reserved: u8,
}

fn view(request_id: u64, r: Request<'_>) -> RequestView {
    let mut present = 0;
    if r.device_preference.is_some() {
        present |= DEVICE;
    }
    if r.worker_class.is_some() {
        present |= WORKER;
    }
    if r.spatial_affinity_key.is_some() {
        present |= AFFINITY;
    }
    if r.preferred_numa_node.is_some() {
        present |= NUMA;
    }
    if r.deadline_unix_ns.is_some() {
        present |= DEADLINE;
    }
    if r.locality_placement.is_some() {
        present |= PLACEMENT;
    }
    if r.locality_placement.and_then(|p| p.numa_node).is_some() {
        present |= PLACEMENT_NODE;
    }
    RequestView {
        task_id: r.task_id.into(),
        source: r.source.into(),
        destination: r.destination.into(),
        kind: r.kind.into(),
        payload: r.payload.into(),
        device_preference: r.device_preference.unwrap_or_default().into(),
        request_id,
        spatial_affinity_key: r.spatial_affinity_key.unwrap_or_default(),
        deadline_unix_ns: r.deadline_unix_ns.unwrap_or_default(),
        placement_max_bytes: r.locality_placement.map_or(0, |p| p.max_bytes),
        timeout_ms: r.timeout_ms,
        preferred_numa_node: r.preferred_numa_node.unwrap_or_default(),
        placement_numa_node: r
            .locality_placement
            .and_then(|p| p.numa_node)
            .unwrap_or_default(),
        present,
        priority: r.priority,
        worker_class: r.worker_class.unwrap_or_default() as u8,
        placement_mode: r.locality_placement.map_or(0, |p| p.mode),
        reserved: 0,
    }
}

/// Decode a BRK1 (version 1) or BRK2 (version 2) request body.
/// Return 0 on success, 1 on rejection/invalid arguments.
/// Output is not modified on rejection. All nonempty spans borrow input.
///
/// # Safety
///
/// The caller must provide a readable contiguous input allocation of `len`
/// bytes, immutable during the call and for the lifetime of the returned
/// spans. `out` must be valid, aligned and writable for one RequestView and
/// not overlap input. No allocation or ownership is transferred.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_decode_request_v1(
    version: u8,
    data: *const u8,
    len: usize,
    max_frame: usize,
    max_payload: usize,
    max_string: usize,
    out: *mut RequestView,
) -> u32 {
    if data.is_null() || out.is_null() || len > max_frame || len > isize::MAX as usize {
        return 1;
    }
    // SAFETY: the input allocation and lifetime are caller obligations.
    let body = unsafe { std::slice::from_raw_parts(data, len) };
    let limits = Limits {
        frame: max_frame,
        payload: max_payload,
        string: max_string,
    };
    let result = match version {
        1 => decode_brk1_request(body, limits).map(|r| (0, r)),
        2 => decode_brk2_request(body, limits),
        _ => return 1,
    };
    if let Ok((id, request)) = result {
        // SAFETY: the caller guarantees a valid, non-overlapping output.
        unsafe { ptr::write(out, view(id, request)) };
        0
    } else {
        1
    }
}
