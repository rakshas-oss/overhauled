// SPDX-License-Identifier: MIT
//! Borrowed, caller-owned native wire data for MED1, RTP and YKRF.

use crate::{
    ffi::Span,
    media::{self, Error, MedFields, MedHeader},
    portable_ffi::{read, valid},
};

#[repr(C)]
pub struct MedView {
    pub fields: MedFields,
    pub codec: Span,
    pub stream_id: Span,
    pub payload: Span,
}

#[repr(C)]
pub struct RtpView {
    pub extension: Span,
    pub payload: Span,
    pub csrc: [u32; 15],
    pub timestamp: u32,
    pub ssrc: u32,
    pub sequence: u16,
    pub extension_profile: u16,
    pub marker: u8,
    pub payload_type: u8,
    pub csrc_count: u8,
    pub has_extension: u8,
    pub padding: u8,
}

#[repr(C)]
pub struct YkrfView {
    pub payload: Span,
    pub offset: u32,
    pub length: u32,
}

/// # Safety
/// Input must be valid immutable storage that outlives the returned spans.
/// Output must be writable, aligned, and disjoint from input.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_med_decode_v1(
    data: *const u8,
    len: usize,
    max_payload: usize,
    max_string: usize,
    out: *mut MedView,
) -> u32 {
    if !valid(data, len) || !valid(out, 1) {
        return Error::Output as u32;
    }
    // SAFETY: caller supplies live immutable input and separate output.
    match unsafe { media::decode_med1(read(data, len), max_payload, max_string) } {
        Ok(frame) => {
            unsafe {
                out.write(MedView {
                    fields: frame.fields,
                    codec: frame.codec.into(),
                    stream_id: frame.stream_id.into(),
                    payload: frame.payload.into(),
                })
            };
            0
        }
        Err(e) => e as u32,
    }
}

/// # Safety
/// Fields must be initialized and output must be writable and disjoint.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_med_header_v1(
    fields: *const MedFields,
    codec_len: usize,
    stream_len: usize,
    payload_len: usize,
    max_payload: usize,
    max_string: usize,
    out: *mut MedHeader,
) -> u32 {
    if !valid(fields, 1) || !valid(out, 1) {
        return Error::Output as u32;
    }
    // SAFETY: live initialized fields and disjoint output are caller obligations.
    let result = media::med1_header(
        unsafe { &*fields },
        codec_len,
        stream_len,
        payload_len,
        max_payload,
        max_string,
    );
    match result {
        Ok(header) => {
            unsafe { out.write(header) };
            0
        }
        Err(e) => e as u32,
    }
}

/// # Safety
/// Input must remain valid immutable storage while returned spans are used.
/// Output must be writable and nonoverlapping.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_rtp_decode_v1(
    data: *const u8,
    len: usize,
    max_datagram: usize,
    out: *mut RtpView,
) -> u32 {
    if !valid(data, len) || !valid(out, 1) {
        return Error::Output as u32;
    }
    // SAFETY: caller supplies live immutable input and separate output.
    match unsafe { media::decode_rtp(read(data, len), max_datagram) } {
        Ok(packet) => {
            let (extension_profile, extension) = packet.extension.unwrap_or((0, &[]));
            unsafe {
                out.write(RtpView {
                    extension: extension.into(),
                    payload: packet.payload.into(),
                    csrc: packet.csrc,
                    timestamp: packet.timestamp,
                    ssrc: packet.ssrc,
                    sequence: packet.sequence,
                    extension_profile,
                    marker: u8::from(packet.marker),
                    payload_type: packet.payload_type,
                    csrc_count: packet.csrc_count,
                    has_extension: u8::from(packet.extension.is_some()),
                    padding: packet.padding,
                })
            };
            0
        }
        Err(e) => e as u32,
    }
}

/// # Safety
/// Input must remain valid immutable storage while payload span is used.
/// Output must be writable and nonoverlapping.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_ykrf_decode_v1(
    data: *const u8,
    len: usize,
    out: *mut YkrfView,
) -> u32 {
    if !valid(data, len) || !valid(out, 1) {
        return Error::Output as u32;
    }
    // SAFETY: caller provides live immutable input and separate output.
    match unsafe { media::decode_ykrf(read(data, len)) } {
        Ok(fragment) => {
            unsafe {
                out.write(YkrfView {
                    payload: fragment.payload.into(),
                    offset: fragment.offset,
                    length: fragment.length,
                })
            };
            0
        }
        Err(e) => e as u32,
    }
}

/// # Safety
/// Output must be writable for 16 bytes.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_ykrf_header_v1(
    offset: u32,
    length: u32,
    payload_len: usize,
    out: *mut u8,
) -> u32 {
    if !valid(out, 16) {
        return Error::Output as u32;
    }
    match media::ykrf_header(offset, length, payload_len) {
        Ok(header) => {
            // SAFETY: output is writable and stack header does not overlap it.
            unsafe { std::ptr::copy_nonoverlapping(header.as_ptr(), out, header.len()) };
            0
        }
        Err(e) => e as u32,
    }
}
