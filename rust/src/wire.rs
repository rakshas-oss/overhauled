// SPDX-License-Identifier: MIT
//! BRK1 and BRK2 broker-side body codecs. The TCP length prefix is separate.
//! Decoders borrow the frame; no copies of request payloads or strings are made.

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Limits {
    pub frame: usize,
    pub payload: usize,
    pub string: usize,
}

impl Default for Limits {
    fn default() -> Self {
        Self {
            frame: 1024 * 1024,
            payload: 512 * 1024,
            string: 1024,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    Header,
    Truncated,
    Trailing,
    Limit,
    Invalid,
    Duplicate,
    UnknownCritical,
}

type Result<T> = std::result::Result<T, Error>;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
#[repr(u8)]
pub enum WorkerClass {
    Control = 0,
    RealtimeSpatial = 1,
    #[default]
    Throughput = 2,
    ExactCpu = 3,
    Inference = 4,
}

impl WorkerClass {
    pub fn parse(value: &[u8]) -> Result<Self> {
        match value {
            b"control" => Ok(Self::Control),
            b"realtime-spatial" => Ok(Self::RealtimeSpatial),
            b"throughput" => Ok(Self::Throughput),
            b"exact-cpu" => Ok(Self::ExactCpu),
            b"inference" => Ok(Self::Inference),
            _ => Err(Error::Invalid),
        }
    }

    pub fn as_bytes(self) -> &'static [u8] {
        match self {
            Self::Control => b"control",
            Self::RealtimeSpatial => b"realtime-spatial",
            Self::Throughput => b"throughput",
            Self::ExactCpu => b"exact-cpu",
            Self::Inference => b"inference",
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PlacementIntent {
    pub mode: u8,
    pub numa_node: Option<u32>,
    pub max_bytes: u64,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PlacementResult {
    pub outcome: u8,
    pub applied_numa_node: Option<u32>,
    pub reason: Option<u16>,
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Request<'a> {
    // BRK1 accepts arbitrary bytes in these strings; BRK2 requires UTF-8.
    pub task_id: &'a [u8],
    pub source: &'a [u8],
    pub destination: &'a [u8],
    pub kind: &'a [u8],
    pub priority: u8,
    pub timeout_ms: u32,
    pub payload: &'a [u8],
    pub device_preference: Option<&'a [u8]>,
    pub worker_class: Option<WorkerClass>,
    pub spatial_affinity_key: Option<u64>,
    pub preferred_numa_node: Option<u32>,
    pub deadline_unix_ns: Option<u64>,
    pub locality_placement: Option<PlacementIntent>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Status {
    Ok = 0,
    Rejected = 1,
    Error = 2,
    Timeout = 3,
}

impl TryFrom<u8> for Status {
    type Error = Error;

    fn try_from(value: u8) -> Result<Self> {
        match value {
            0 => Ok(Self::Ok),
            1 => Ok(Self::Rejected),
            2 => Ok(Self::Error),
            3 => Ok(Self::Timeout),
            _ => Err(Error::Invalid),
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Backend {
    Cpu,
    Gpu,
    Npu,
}

impl Backend {
    fn as_bytes(self) -> &'static [u8] {
        match self {
            Self::Cpu => b"cpu",
            Self::Gpu => b"gpu",
            Self::Npu => b"npu",
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct WorkerTelemetry {
    pub class: WorkerClass,
    pub queue_wait_us: u64,
    pub service_time_us: u64,
    pub worker_id: u32,
    pub numa_node: Option<u32>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Response<'a> {
    pub task_id: &'a [u8],
    pub status: Status,
    pub selected_gpu: i32,
    pub latency_ms: u64,
    pub result: &'a [u8],
    pub error: &'a [u8],
    pub backend: Backend,
    pub telemetry: Option<WorkerTelemetry>,
    pub locality_placement: Option<PlacementResult>,
}

struct Reader<'a> {
    rest: &'a [u8],
}

impl<'a> Reader<'a> {
    fn take(&mut self, n: usize) -> Result<&'a [u8]> {
        if n > self.rest.len() {
            return Err(Error::Truncated);
        }
        let (value, rest) = self.rest.split_at(n);
        self.rest = rest;
        Ok(value)
    }

    fn u8(&mut self) -> Result<u8> {
        Ok(self.take(1)?[0])
    }

    fn u16(&mut self) -> Result<u16> {
        Ok(u16::from_be_bytes(
            self.take(2)?.try_into().map_err(|_| Error::Truncated)?,
        ))
    }

    fn u32(&mut self) -> Result<u32> {
        Ok(u32::from_be_bytes(
            self.take(4)?.try_into().map_err(|_| Error::Truncated)?,
        ))
    }

    fn u64(&mut self) -> Result<u64> {
        Ok(u64::from_be_bytes(
            self.take(8)?.try_into().map_err(|_| Error::Truncated)?,
        ))
    }

    fn string(&mut self, limit: usize) -> Result<&'a [u8]> {
        let len = usize::from(self.u16()?);
        if len > limit {
            return Err(Error::Limit);
        }
        self.take(len)
    }

    fn blob(&mut self, limit: usize) -> Result<&'a [u8]> {
        let len = self.u32()? as usize;
        if len > limit {
            return Err(Error::Limit);
        }
        self.take(len)
    }

    fn finish(self) -> Result<()> {
        if self.rest.is_empty() {
            Ok(())
        } else {
            Err(Error::Trailing)
        }
    }
}

fn brk1_reader(body: &[u8], kind: u8, limits: Limits) -> Result<Reader<'_>> {
    if body.len() > limits.frame {
        return Err(Error::Limit);
    }
    let mut r = Reader { rest: body };
    if r.take(4)? != b"BRK1" || r.u16()? != 1 || r.u8()? != kind || r.u8()? != 0 {
        return Err(Error::Header);
    }
    Ok(r)
}

fn validate_request(req: &Request<'_>, limits: Limits) -> Result<()> {
    for text in [req.task_id, req.source, req.destination, req.kind] {
        if text.is_empty() {
            return Err(Error::Invalid);
        }
        if text.len() > limits.string {
            return Err(Error::Limit);
        }
    }
    if req.timeout_ms == 0 || req.timeout_ms > 300_000 {
        return Err(Error::Invalid);
    }
    if req.payload.len() > limits.payload {
        return Err(Error::Limit);
    }
    if let Some(p) = req.locality_placement {
        if !matches!(p.mode, 1..=3)
            || p.max_bytes == 0
            || p.max_bytes > req.payload.len() as u64
            || (p.mode == 3) == p.numa_node.is_some()
        {
            return Err(Error::Invalid);
        }
    }
    Ok(())
}

pub fn decode_brk1_request(body: &[u8], limits: Limits) -> Result<Request<'_>> {
    let mut r = brk1_reader(body, 1, limits)?;
    let req = Request {
        task_id: r.string(limits.string)?,
        source: r.string(limits.string)?,
        destination: r.string(limits.string)?,
        kind: r.string(limits.string)?,
        priority: r.u8()?,
        timeout_ms: r.u32()?,
        payload: r.blob(limits.payload)?,
        ..Request::default()
    };
    r.finish()?;
    validate_request(&req, limits)?;
    Ok(req)
}

pub fn decode_brk1_response(body: &[u8], limits: Limits) -> Result<Response<'_>> {
    let mut r = brk1_reader(body, 2, limits)?;
    let response = Response {
        task_id: r.string(limits.string)?,
        status: Status::try_from(r.u8()?)?,
        selected_gpu: r.u32()? as i32,
        latency_ms: r.u64()?,
        result: r.blob(limits.payload)?,
        error: r.string(limits.string)?,
        backend: Backend::Cpu,
        telemetry: None,
        locality_placement: None,
    };
    r.finish()?;
    Ok(response)
}

fn append(out: &mut Vec<u8>, bytes: &[u8], limit: usize) -> Result<()> {
    if bytes.len() > limit.saturating_sub(out.len()) || out.len() > limit {
        return Err(Error::Limit);
    }
    out.extend_from_slice(bytes);
    Ok(())
}

fn append_string(out: &mut Vec<u8>, bytes: &[u8], limits: Limits) -> Result<()> {
    if bytes.len() > limits.string {
        return Err(Error::Limit);
    }
    let len = u16::try_from(bytes.len()).map_err(|_| Error::Limit)?;
    append(out, &len.to_be_bytes(), limits.frame)?;
    append(out, bytes, limits.frame)
}

fn append_blob(out: &mut Vec<u8>, bytes: &[u8], limits: Limits) -> Result<()> {
    if bytes.len() > limits.payload {
        return Err(Error::Limit);
    }
    let len = u32::try_from(bytes.len()).map_err(|_| Error::Limit)?;
    append(out, &len.to_be_bytes(), limits.frame)?;
    append(out, bytes, limits.frame)
}

pub fn encode_brk1_request(req: &Request<'_>, limits: Limits) -> Result<Vec<u8>> {
    validate_request(req, limits)?;
    let mut out = Vec::new();
    append(&mut out, b"BRK1\x00\x01\x01\x00", limits.frame)?;
    for text in [req.task_id, req.source, req.destination, req.kind] {
        append_string(&mut out, text, limits)?;
    }
    append(&mut out, &[req.priority], limits.frame)?;
    append(&mut out, &req.timeout_ms.to_be_bytes(), limits.frame)?;
    append_blob(&mut out, req.payload, limits)?;
    Ok(out)
}

pub fn encode_brk1_response(res: &Response<'_>, limits: Limits) -> Result<Vec<u8>> {
    let mut out = Vec::new();
    append(&mut out, b"BRK1\x00\x01\x02\x00", limits.frame)?;
    append_string(&mut out, res.task_id, limits)?;
    append(&mut out, &[res.status as u8], limits.frame)?;
    append(&mut out, &res.selected_gpu.to_be_bytes(), limits.frame)?;
    append(&mut out, &res.latency_ms.to_be_bytes(), limits.frame)?;
    append_blob(&mut out, res.result, limits)?;
    append_string(&mut out, res.error, limits)?;
    Ok(out)
}

#[derive(Clone, Copy)]
struct Field<'a> {
    kind: u8,
    flags: u8,
    value: &'a [u8],
}

impl<'a> Field<'a> {
    fn bytes(self, kind: u8) -> Result<&'a [u8]> {
        if self.kind != kind {
            return Err(Error::Invalid);
        }
        Ok(self.value)
    }

    fn fixed<const N: usize>(self, kind: u8) -> Result<[u8; N]> {
        self.bytes(kind)?.try_into().map_err(|_| Error::Invalid)
    }

    fn u8(self) -> Result<u8> {
        Ok(self.fixed::<1>(1)?[0])
    }

    fn u16(self) -> Result<u16> {
        Ok(u16::from_be_bytes(self.fixed(2)?))
    }

    fn u32(self) -> Result<u32> {
        Ok(u32::from_be_bytes(self.fixed(3)?))
    }

    fn u64(self) -> Result<u64> {
        Ok(u64::from_be_bytes(self.fixed(4)?))
    }

    fn text(self, max: usize) -> Result<&'a [u8]> {
        let value = self.bytes(8)?;
        if value.len() > max {
            return Err(Error::Limit);
        }
        if value.is_empty() || std::str::from_utf8(value).is_err() {
            return Err(Error::Invalid);
        }
        Ok(value)
    }
}

// Retain only known fields. Unknown optional fields still participate in the
// fixed-size duplicate bitmap and total field count.
fn fields<const N: usize>(body: &[u8], max_fields: usize) -> Result<[Option<Field<'_>>; N]> {
    let mut r = Reader { rest: body };
    let mut known = [None; N];
    let mut seen = [0u64; 1024];
    let mut count = 0;
    while !r.rest.is_empty() {
        if count >= max_fields {
            return Err(Error::Limit);
        }
        count += 1;
        let id = usize::from(r.u16()?);
        let kind = r.u8()?;
        let flags = r.u8()?;
        let size = r.u32()? as usize;
        if flags & !3 != 0 || !(1..=12).contains(&kind) {
            return Err(Error::Invalid);
        }
        let value = r.take(size)?;
        let bit = 1u64 << (id % 64);
        if seen[id / 64] & bit != 0 {
            return Err(Error::Duplicate);
        }
        seen[id / 64] |= bit;
        if id > 0 && id <= N {
            known[id - 1] = Some(Field { kind, flags, value });
        } else if flags & 1 != 0 {
            return Err(Error::UnknownCritical);
        }
    }
    Ok(known)
}

fn required(field: Option<Field<'_>>) -> Result<Field<'_>> {
    field.ok_or(Error::Invalid)
}

fn placement(field: Field<'_>, payload_len: usize) -> Result<PlacementIntent> {
    let p = fields::<5>(field.bytes(11)?, 16)?;
    if field.flags & 2 != 0 || p.iter().flatten().any(|f| f.flags & 2 != 0) {
        return Err(Error::Invalid);
    }
    if required(p[0])?.u16()? != 1 || required(p[1])?.u8()? != 1 {
        return Err(Error::Invalid);
    }
    let mode = required(p[2])?.u8()?;
    let numa_node = p[3].map(Field::u32).transpose()?;
    let max_bytes = required(p[4])?.u64()?;
    if !matches!(mode, 1..=3)
        || (mode == 3) == numa_node.is_some()
        || max_bytes == 0
        || max_bytes > payload_len as u64
        || (field.flags & 1 != 0) != (mode != 1)
    {
        return Err(Error::Invalid);
    }
    Ok(PlacementIntent {
        mode,
        numa_node,
        max_bytes,
    })
}

pub fn decode_brk2_request(body: &[u8], limits: Limits) -> Result<(u64, Request<'_>)> {
    if body.len() < 32 || body.len() > limits.frame {
        return Err(Error::Limit);
    }
    let mut r = Reader { rest: body };
    if r.take(4)? != b"BRK2" || r.u8()? != 2 {
        return Err(Error::Header);
    }
    let _minor = r.u8()?;
    if r.u16()? != 32 || r.u16()? != 3 || r.u16()? != 0 {
        return Err(Error::Header);
    }
    let request_id = r.u64()?;
    if r.u32()? != 1 || r.u16()? != 1 || r.u16()? != 0 {
        return Err(Error::Header);
    }
    let size = r.u32()? as usize;
    if size > limits.payload || size != r.rest.len() {
        return Err(Error::Limit);
    }
    let f = fields::<14>(r.rest, 4096)?;
    // Idempotency UUID is validated but not consumed by the current broker.
    if let Some(key) = f[7] {
        key.fixed::<16>(12)?;
    }
    let deadline_unix_ns = f[8].map(Field::u64).transpose()?;
    if deadline_unix_ns.is_some_and(|d| d == 0 || d > i64::MAX as u64) {
        return Err(Error::Invalid);
    }
    let device_preference = f[9].map(|x| x.bytes(8)).transpose()?;
    if device_preference.is_some_and(|d| !matches!(d, b"cpu" | b"gpu" | b"npu" | b"auto")) {
        return Err(Error::Invalid);
    }
    let worker_class = f[10]
        .map(|x| WorkerClass::parse(x.text(limits.string)?))
        .transpose()?;
    let spatial_affinity_key = f[11].map(Field::u64).transpose()?;
    if worker_class == Some(WorkerClass::RealtimeSpatial) && spatial_affinity_key.is_none() {
        return Err(Error::Invalid);
    }
    let payload = required(f[6])?.bytes(9)?;
    let req = Request {
        task_id: required(f[0])?.text(limits.string)?,
        source: required(f[1])?.text(limits.string)?,
        destination: required(f[2])?.text(limits.string)?,
        kind: required(f[3])?.text(limits.string)?,
        priority: required(f[4])?.u8()?,
        timeout_ms: required(f[5])?.u32()?,
        payload,
        device_preference,
        worker_class,
        spatial_affinity_key,
        preferred_numa_node: f[12].map(Field::u32).transpose()?,
        deadline_unix_ns,
        locality_placement: f[13].map(|x| placement(x, payload.len())).transpose()?,
    };
    validate_request(&req, limits)?;
    Ok((request_id, req))
}

fn tlv(out: &mut Vec<u8>, id: u16, kind: u8, value: &[u8], max: usize) -> Result<()> {
    let len = u32::try_from(value.len()).map_err(|_| Error::Limit)?;
    append(out, &id.to_be_bytes(), max)?;
    append(out, &[kind, 0], max)?;
    append(out, &len.to_be_bytes(), max)?;
    append(out, value, max)
}

pub fn encode_brk2_response(
    res: &Response<'_>,
    request_id: u64,
    limits: Limits,
) -> Result<Vec<u8>> {
    if res.task_id.len() > limits.string || res.result.len() > limits.payload {
        return Err(Error::Limit);
    }
    let max = limits.frame.checked_sub(32).ok_or(Error::Limit)?;
    let max = max.min(limits.payload).min(u32::MAX as usize);
    let mut p = Vec::new();
    tlv(&mut p, 1, 8, res.task_id, max)?;
    tlv(&mut p, 2, 1, &[res.status as u8], max)?;
    tlv(
        &mut p,
        3,
        5,
        &i64::from(res.selected_gpu).to_be_bytes(),
        max,
    )?;
    tlv(&mut p, 4, 4, &res.latency_ms.to_be_bytes(), max)?;
    tlv(&mut p, 5, 9, res.result, max)?;
    tlv(
        &mut p,
        6,
        8,
        &res.error[..res.error.len().min(limits.string)],
        max,
    )?;
    tlv(&mut p, 7, 8, res.backend.as_bytes(), max)?;
    // Preserve the existing encoder's field order: locality precedes telemetry.
    if let Some(result) = res.locality_placement {
        if (result.outcome == 1) == result.reason.is_some()
            || (result.outcome == 2
                && (res.status != Status::Rejected || result.applied_numa_node.is_some()))
        {
            return Err(Error::Invalid);
        }
        let mut nested = Vec::new();
        tlv(&mut nested, 1, 2, &1u16.to_be_bytes(), max)?;
        tlv(&mut nested, 2, 1, &[1], max)?;
        tlv(&mut nested, 3, 1, &[result.outcome], max)?;
        if let Some(node) = result.applied_numa_node {
            tlv(&mut nested, 4, 3, &node.to_be_bytes(), max)?;
        }
        if let Some(reason) = result.reason {
            tlv(&mut nested, 5, 2, &reason.to_be_bytes(), max)?;
        }
        tlv(&mut p, 13, 11, &nested, max)?;
    }
    if let Some(t) = res.telemetry {
        tlv(&mut p, 8, 8, t.class.as_bytes(), max)?;
        tlv(&mut p, 9, 4, &t.queue_wait_us.to_be_bytes(), max)?;
        tlv(&mut p, 10, 4, &t.service_time_us.to_be_bytes(), max)?;
        tlv(&mut p, 11, 3, &t.worker_id.to_be_bytes(), max)?;
        if let Some(node) = t.numa_node {
            tlv(&mut p, 12, 3, &node.to_be_bytes(), max)?;
        }
    }
    let mut out = Vec::new();
    append(
        &mut out,
        b"BRK2\x02\x00\x00\x20\x00\x04\x00\x05",
        limits.frame,
    )?;
    append(&mut out, &request_id.to_be_bytes(), limits.frame)?;
    append(&mut out, &2u32.to_be_bytes(), limits.frame)?;
    append(&mut out, &1u16.to_be_bytes(), limits.frame)?;
    append(&mut out, &0u16.to_be_bytes(), limits.frame)?;
    append(&mut out, &(p.len() as u32).to_be_bytes(), limits.frame)?;
    append(&mut out, &p, limits.frame)?;
    Ok(out)
}
