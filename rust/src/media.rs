// SPDX-License-Identifier: MIT
//! MED1, RTP and YKRF wire codecs. Payloads remain borrowed until the caller
//! commits an accepted frame. Codec and stream identifiers are byte strings.

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u32)]
pub enum Error {
    Truncated = 1,
    Magic = 2,
    Version = 3,
    Type = 4,
    StringLimit = 5,
    PayloadLimit = 6,
    Flags = 7,
    Trailing = 8,
    RtpLength = 9,
    RtpVersion = 10,
    RtpCsrc = 11,
    RtpExtensionHeader = 12,
    RtpExtensionData = 13,
    RtpPadding = 14,
    YkrfHeader = 15,
    YkrfRange = 16,
    Output = 17,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub struct MedFields {
    pub sequence_number: u64,
    pub timestamp_ns: u64,
    pub sample_rate: u32,
    pub width: u32,
    pub height: u32,
    pub channels: u32,
    pub media_type: u8,
    pub flags: u8,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct MedFrame<'a> {
    pub fields: MedFields,
    pub codec: &'a [u8],
    pub stream_id: &'a [u8],
    pub payload: &'a [u8],
}

struct Reader<'a> {
    data: &'a [u8],
}

impl<'a> Reader<'a> {
    fn take(&mut self, size: usize) -> Result<&'a [u8], Error> {
        if size > self.data.len() {
            return Err(Error::Truncated);
        }
        let (value, rest) = self.data.split_at(size);
        self.data = rest;
        Ok(value)
    }

    fn array<const N: usize>(&mut self) -> Result<[u8; N], Error> {
        self.take(N)?.try_into().map_err(|_| Error::Truncated)
    }

    fn u8(&mut self) -> Result<u8, Error> {
        Ok(self.array::<1>()?[0])
    }

    fn u16(&mut self) -> Result<u16, Error> {
        Ok(u16::from_be_bytes(self.array()?))
    }

    fn u32(&mut self) -> Result<u32, Error> {
        Ok(u32::from_be_bytes(self.array()?))
    }

    fn u64(&mut self) -> Result<u64, Error> {
        Ok(u64::from_be_bytes(self.array()?))
    }

    fn string(&mut self, limit: usize) -> Result<&'a [u8], Error> {
        let length = usize::from(self.u16()?);
        if length > limit {
            return Err(Error::StringLimit);
        }
        self.take(length)
    }
}

pub fn decode_med1(
    body: &[u8],
    max_payload: usize,
    max_string: usize,
) -> Result<MedFrame<'_>, Error> {
    let mut reader = Reader { data: body };
    let magic = reader.array::<4>()?;
    let version = reader.u16()?;
    if &magic != b"MED1" {
        return Err(Error::Magic);
    }
    if version != 1 {
        return Err(Error::Version);
    }
    let media_type = reader.u8()?;
    if media_type > 2 {
        return Err(Error::Type);
    }
    let codec = reader.string(max_string)?;
    let stream_id = reader.string(max_string)?;
    let fields = MedFields {
        sequence_number: reader.u64()?,
        timestamp_ns: reader.u64()?,
        sample_rate: reader.u32()?,
        width: reader.u32()?,
        height: reader.u32()?,
        channels: reader.u32()?,
        media_type,
        flags: reader.u8()?,
    };
    if fields.flags & !3 != 0 {
        return Err(Error::Flags);
    }
    let size = reader.u32()? as usize;
    if size > max_payload {
        return Err(Error::PayloadLimit);
    }
    let payload = reader.take(size)?;
    if !reader.data.is_empty() {
        return Err(Error::Trailing);
    }
    Ok(MedFrame {
        fields,
        codec,
        stream_id,
        payload,
    })
}

// Fixed MED1 portions straddle the two variable-length identifiers.
#[repr(C)]
pub struct MedHeader {
    pub prefix: [u8; 9],
    pub stream_length: [u8; 2],
    pub suffix: [u8; 37],
}

pub fn med1_header(
    fields: &MedFields,
    codec_len: usize,
    stream_len: usize,
    payload_len: usize,
    max_payload: usize,
    max_string: usize,
) -> Result<MedHeader, Error> {
    if fields.media_type > 2 {
        return Err(Error::Type);
    }
    if fields.flags & !3 != 0 {
        return Err(Error::Flags);
    }
    if codec_len > max_string || stream_len > max_string {
        return Err(Error::StringLimit);
    }
    let codec_len = u16::try_from(codec_len).map_err(|_| Error::StringLimit)?;
    let stream_len = u16::try_from(stream_len).map_err(|_| Error::StringLimit)?;
    if payload_len > max_payload {
        return Err(Error::PayloadLimit);
    }
    let payload_len = u32::try_from(payload_len).map_err(|_| Error::PayloadLimit)?;
    let mut prefix = [0; 9];
    prefix[..6].copy_from_slice(b"MED1\x00\x01");
    prefix[6] = fields.media_type;
    prefix[7..].copy_from_slice(&codec_len.to_be_bytes());
    let mut suffix = [0; 37];
    suffix[..8].copy_from_slice(&fields.sequence_number.to_be_bytes());
    suffix[8..16].copy_from_slice(&fields.timestamp_ns.to_be_bytes());
    for (i, v) in [
        fields.sample_rate,
        fields.width,
        fields.height,
        fields.channels,
    ]
    .into_iter()
    .enumerate()
    {
        suffix[16 + i * 4..20 + i * 4].copy_from_slice(&v.to_be_bytes());
    }
    suffix[32] = fields.flags;
    suffix[33..].copy_from_slice(&payload_len.to_be_bytes());
    Ok(MedHeader {
        prefix,
        stream_length: stream_len.to_be_bytes(),
        suffix,
    })
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct RtpPacket<'a> {
    pub marker: bool,
    pub payload_type: u8,
    pub sequence: u16,
    pub timestamp: u32,
    pub ssrc: u32,
    pub csrc: [u32; 15],
    pub csrc_count: u8,
    pub extension: Option<(u16, &'a [u8])>,
    pub padding: u8,
    pub payload: &'a [u8],
}

pub fn decode_rtp(body: &[u8], max_datagram: usize) -> Result<RtpPacket<'_>, Error> {
    if body.len() < 12 || body.len() > max_datagram {
        return Err(Error::RtpLength);
    }
    let mut r = Reader { data: body };
    let first = r.u8()?;
    if first >> 6 != 2 {
        return Err(Error::RtpVersion);
    }
    let second = r.u8()?;
    let sequence = r.u16()?;
    let timestamp = r.u32()?;
    let ssrc = r.u32()?;
    let csrc_count = first & 15;
    let mut csrc = [0u32; 15];
    for value in &mut csrc[..usize::from(csrc_count)] {
        *value = r.u32().map_err(|_| Error::RtpCsrc)?;
    }
    let extension = if first & 16 != 0 {
        let profile = r.u16().map_err(|_| Error::RtpExtensionHeader)?;
        let words = r.u16().map_err(|_| Error::RtpExtensionHeader)?;
        let data = r
            .take(usize::from(words) * 4)
            .map_err(|_| Error::RtpExtensionData)?;
        Some((profile, data))
    } else {
        None
    };
    let padding = if first & 32 != 0 {
        let padding = *body.last().ok_or(Error::RtpPadding)?;
        if padding == 0 || usize::from(padding) > r.data.len() {
            return Err(Error::RtpPadding);
        }
        padding
    } else {
        0
    };
    Ok(RtpPacket {
        marker: second & 128 != 0,
        payload_type: second & 127,
        sequence,
        timestamp,
        ssrc,
        csrc,
        csrc_count,
        extension,
        padding,
        payload: &r.data[..r.data.len() - usize::from(padding)],
    })
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Ykrf<'a> {
    pub offset: u32,
    pub length: u32,
    pub payload: &'a [u8],
}

fn valid_ykrf(offset: u32, length: u32, payload_len: usize) -> bool {
    length != 0 && offset <= length && payload_len > 0 && payload_len <= (length - offset) as usize
}

pub fn decode_ykrf(body: &[u8]) -> Result<Ykrf<'_>, Error> {
    if body.len() <= 16 || &body[..8] != b"YKRF\x01\x00\x00\x00" {
        return Err(Error::YkrfHeader);
    }
    let mut r = Reader { data: &body[8..] };
    let offset = r.u32()?;
    let length = r.u32()?;
    if !valid_ykrf(offset, length, r.data.len()) {
        return Err(Error::YkrfRange);
    }
    Ok(Ykrf {
        offset,
        length,
        payload: r.data,
    })
}

pub fn ykrf_header(offset: u32, length: u32, payload_len: usize) -> Result<[u8; 16], Error> {
    if !valid_ykrf(offset, length, payload_len) {
        return Err(Error::YkrfRange);
    }
    let mut header = [0; 16];
    header[..8].copy_from_slice(b"YKRF\x01\x00\x00\x00");
    header[8..12].copy_from_slice(&offset.to_be_bytes());
    header[12..16].copy_from_slice(&length.to_be_bytes());
    Ok(header)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn media_header_and_borrowed_payload_roundtrip() {
        let fields = MedFields {
            sequence_number: 11,
            timestamp_ns: 42,
            width: 1920,
            height: 1080,
            media_type: 0,
            flags: 3,
            ..MedFields::default()
        };
        let header = med1_header(&fields, 3, 2, 2, 2, 3).unwrap();
        let mut wire = header.prefix.to_vec();
        wire.extend(b"raw");
        wire.extend(header.stream_length);
        wire.extend(b"id");
        wire.extend(header.suffix);
        wire.extend(b"xy");
        assert_eq!(
            decode_med1(&wire, 2, 3),
            Ok(MedFrame {
                fields,
                codec: b"raw",
                stream_id: b"id",
                payload: b"xy",
            })
        );
        for n in 0..wire.len() {
            assert!(decode_med1(&wire[..n], 2, 3).is_err());
        }
    }

    #[test]
    fn rtp_extensions_padding_and_ykrf_range() {
        let bytes = [
            0xb1, 0xe0, 0, 7, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0xbe, 0xde, 0, 1, 1, 2, 3, 4, 42,
            0, 2,
        ];
        let r = decode_rtp(&bytes, bytes.len()).unwrap();
        assert_eq!(r.csrc[0], 3);
        assert_eq!(r.csrc_count, 1);
        assert_eq!(r.extension, Some((0xbede, [1, 2, 3, 4].as_slice())));
        assert_eq!(r.padding, 2);
        assert_eq!(r.payload, &[42]);
        let mut invalid = bytes;
        invalid[26] = 4;
        assert_eq!(decode_rtp(&invalid, invalid.len()), Err(Error::RtpPadding));
        let mut ykrf = ykrf_header(2, 5, 3).unwrap().to_vec();
        ykrf.extend(b"abc");
        assert_eq!(decode_ykrf(&ykrf).unwrap().payload, b"abc");
        ykrf.push(0);
        assert_eq!(decode_ykrf(&ykrf), Err(Error::YkrfRange));
    }
}
