// SPDX-License-Identifier: MIT
//! NXR1 v1: canonical 81-byte fixed prefix and bounded borrowed payload.

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Fields {
    pub seq_id: u64,
    pub vector: [f64; 6],
    pub divergence: f64,
    pub fluidity: f32,
    pub drag: f32,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u32)]
pub enum Error {
    Truncated = 1,
    Magic = 2,
    Version = 3,
    NonFinite = 4,
    Limit = 5,
    Trailing = 6,
    Output = 7,
}

pub const HEADER_BYTES: usize = 81;

fn valid(fields: &Fields) -> bool {
    fields.vector.iter().all(|v| v.is_finite())
        && fields.divergence.is_finite()
        && fields.fluidity.is_finite()
        && fields.drag.is_finite()
}

pub fn decode(body: &[u8], max_payload: usize) -> Result<(Fields, &[u8]), Error> {
    if body.len() < 13 {
        return Err(Error::Truncated);
    }
    if &body[..4] != b"NXR1" {
        return Err(Error::Magic);
    }
    if body[4] != 1 {
        return Err(Error::Version);
    }
    // Validate fields in legacy order, including on a truncated prefix.
    let mut offset = 5;
    fn take<const N: usize>(body: &[u8], offset: &mut usize) -> Result<[u8; N], Error> {
        let value: [u8; N] = body
            .get(*offset..*offset + N)
            .ok_or(Error::Truncated)?
            .try_into()
            .map_err(|_| Error::Truncated)?;
        *offset += N;
        Ok(value)
    }
    fn read64(body: &[u8], offset: &mut usize) -> Result<f64, Error> {
        let value = f64::from_be_bytes(take(body, offset)?);
        if value.is_finite() {
            Ok(value)
        } else {
            Err(Error::NonFinite)
        }
    }
    fn read32(body: &[u8], offset: &mut usize) -> Result<f32, Error> {
        let value = f32::from_be_bytes(take(body, offset)?);
        if value.is_finite() {
            Ok(value)
        } else {
            Err(Error::NonFinite)
        }
    }
    let seq_id = u64::from_be_bytes(take(body, &mut offset)?);
    let mut vector = [0.0; 6];
    for field in &mut vector {
        *field = read64(body, &mut offset)?;
    }
    let fluidity = read32(body, &mut offset)?;
    let drag = read32(body, &mut offset)?;
    let divergence = read64(body, &mut offset)?;
    let size = u32::from_be_bytes(take(body, &mut offset)?) as usize;
    if size > max_payload {
        return Err(Error::Limit);
    }
    let payload = &body[offset..];
    if payload.len() != size {
        return Err(if payload.len() < size {
            Error::Truncated
        } else {
            Error::Trailing
        });
    }
    Ok((
        Fields {
            seq_id,
            vector,
            divergence,
            fluidity,
            drag,
        },
        payload,
    ))
}

pub fn encode_header(
    fields: &Fields,
    payload_len: usize,
    max_payload: usize,
) -> Result<[u8; HEADER_BYTES], Error> {
    if payload_len > max_payload || payload_len > u32::MAX as usize {
        return Err(Error::Limit);
    }
    if !valid(fields) {
        return Err(Error::NonFinite);
    }
    let mut out = [0u8; HEADER_BYTES];
    out[..5].copy_from_slice(b"NXR1\x01");
    out[5..13].copy_from_slice(&fields.seq_id.to_be_bytes());
    for (i, value) in fields.vector.iter().enumerate() {
        let start = 13 + i * 8;
        out[start..start + 8].copy_from_slice(&value.to_be_bytes());
    }
    out[61..65].copy_from_slice(&fields.fluidity.to_be_bytes());
    out[65..69].copy_from_slice(&fields.drag.to_be_bytes());
    out[69..77].copy_from_slice(&fields.divergence.to_be_bytes());
    out[77..81].copy_from_slice(&(payload_len as u32).to_be_bytes());
    Ok(out)
}

pub fn encode(
    fields: &Fields,
    payload: &[u8],
    max_payload: usize,
    out: &mut [u8],
) -> Result<usize, Error> {
    let header = encode_header(fields, payload.len(), max_payload)?;
    let size = HEADER_BYTES
        .checked_add(payload.len())
        .ok_or(Error::Limit)?;
    if out.len() < size {
        return Err(Error::Output);
    }
    out[..HEADER_BYTES].copy_from_slice(&header);
    out[HEADER_BYTES..size].copy_from_slice(payload);
    Ok(size)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn shared_cpp_fixture_is_byte_exact() {
        let hex = include_str!("../../tests/fixtures/nxr1-v1.hex").trim();
        let bytes: Vec<u8> = hex
            .as_bytes()
            .chunks_exact(2)
            .map(|pair| u8::from_str_radix(std::str::from_utf8(pair).unwrap(), 16).unwrap())
            .collect();
        let (fields, payload) = decode(&bytes, 4).unwrap();
        assert_eq!(fields.seq_id, 42);
        assert_eq!(payload, &[0xde, 0xad, 0xbe, 0xef]);
        let mut encoded = vec![0; bytes.len()];
        assert_eq!(encode(&fields, payload, 4, &mut encoded), Ok(bytes.len()));
        assert_eq!(encoded, bytes);
    }

    #[test]
    fn canonical_roundtrip_and_limits() {
        let fields = Fields {
            seq_id: 73,
            vector: [1.0, -2.0, 3.0, 4.0, 5.0, 6.0],
            fluidity: 0.25,
            drag: 0.125,
            divergence: -8.0,
        };
        let mut out = [0u8; HEADER_BYTES + 2];
        assert_eq!(encode(&fields, b"xy", 2, &mut out), Ok(83));
        assert_eq!(&out[..5], b"NXR1\x01");
        assert_eq!(&out[77..81], &[0, 0, 0, 2]);
        assert_eq!(decode(&out, 2), Ok((fields, b"xy".as_slice())));
        assert_eq!(decode(&out, 1), Err(Error::Limit));
        for n in 0..out.len() {
            assert!(decode(&out[..n], 2).is_err());
        }
        let before = out;
        let bad = Fields {
            divergence: f64::NAN,
            ..fields
        };
        assert_eq!(encode(&bad, b"xy", 2, &mut out), Err(Error::NonFinite));
        assert_eq!(out, before);
    }
}
