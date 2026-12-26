// SPDX-License-Identifier: MIT
use overhauled_core::wire::*;

fn unhex(value: &str) -> Vec<u8> {
    value
        .as_bytes()
        .chunks_exact(2)
        .map(|pair| u8::from_str_radix(std::str::from_utf8(pair).unwrap(), 16).unwrap())
        .collect()
}

const CORPUS: &str = include_str!("../../tests/fixtures/protocol/brk-conformance-v1.corpus");

#[test]
fn shared_cpp_yukki_corpus() {
    let mut count = 0;
    for line in CORPUS
        .lines()
        .filter(|l| !l.is_empty() && !l.starts_with(';'))
    {
        let row: Vec<_> = line.split('|').collect();
        assert_eq!(row.len(), 5);
        let body = unhex(row[4]);
        let limits = Limits::default();
        let accepted = match (row[1], row[2]) {
            ("BRK1", "request") => {
                let result = decode_brk1_request(&body, limits);
                if let Ok(req) = &result {
                    assert_eq!(encode_brk1_request(req, limits).unwrap(), body);
                }
                result.is_ok()
            }
            ("BRK1", "response") => {
                let result = decode_brk1_response(&body, limits);
                if let Ok(res) = &result {
                    assert_eq!(encode_brk1_response(res, limits).unwrap(), body);
                }
                result.is_ok()
            }
            ("BRK2", "request") => {
                let result = decode_brk2_request(&body, limits);
                if let Ok((id, req)) = &result {
                    assert_eq!(*id, 0x0102_0304_0506_0708);
                    assert_eq!(req.task_id, b"conformance-001");
                    assert_eq!(req.payload, &[0, 1, 2, 255]);
                    assert_eq!(req.timeout_ms, 2500);
                }
                result.is_ok()
            }
            _ => panic!("unsupported corpus row: {}", row[0]),
        };
        assert_eq!(accepted, row[3] == "accept", "{}", row[0]);
        count += 1;
    }
    assert_eq!(count, 17);
}

fn valid_brk2() -> Vec<u8> {
    let row = CORPUS
        .lines()
        .find(|line| line.starts_with("brk2-request-valid|"))
        .unwrap();
    unhex(row.split('|').next_back().unwrap())
}

fn add_field(bytes: &mut Vec<u8>, id: u16, kind: u8, flags: u8, value: &[u8]) {
    bytes.extend(id.to_be_bytes());
    bytes.extend([kind, flags]);
    bytes.extend((value.len() as u32).to_be_bytes());
    bytes.extend(value);
}

fn append_field(body: &mut Vec<u8>, id: u16, kind: u8, flags: u8, value: &[u8]) {
    add_field(body, id, kind, flags, value);
    let size = (body.len() - 32) as u32;
    body[28..32].copy_from_slice(&size.to_be_bytes());
}

#[test]
fn placement_worker_directives_and_exact_limits() {
    let mut body = valid_brk2();
    append_field(&mut body, 10, 8, 0, b"npu");
    append_field(&mut body, 11, 8, 0, b"realtime-spatial");
    assert!(decode_brk2_request(&body, Limits::default()).is_err());
    append_field(&mut body, 12, 4, 0, &17u64.to_be_bytes());
    append_field(&mut body, 13, 3, 0, &2u32.to_be_bytes());
    let mut nested = Vec::new();
    add_field(&mut nested, 1, 2, 0, &1u16.to_be_bytes());
    add_field(&mut nested, 2, 1, 0, &[1]);
    add_field(&mut nested, 3, 1, 0, &[2]);
    add_field(&mut nested, 4, 3, 0, &2u32.to_be_bytes());
    add_field(&mut nested, 5, 4, 0, &4u64.to_be_bytes());
    let mut mismatched_flag = body.clone();
    append_field(&mut mismatched_flag, 14, 11, 0, &nested);
    assert!(decode_brk2_request(&mismatched_flag, Limits::default()).is_err());
    append_field(&mut body, 14, 11, 1, &nested);
    let limits = Limits {
        frame: body.len(),
        payload: body.len() - 32,
        string: 16,
    };
    let (_, req) = decode_brk2_request(&body, limits).unwrap();
    assert_eq!(req.device_preference, Some(b"npu".as_slice()));
    assert_eq!(req.worker_class, Some(WorkerClass::RealtimeSpatial));
    assert_eq!(req.spatial_affinity_key, Some(17));
    assert_eq!(req.preferred_numa_node, Some(2));
    assert_eq!(
        req.locality_placement,
        Some(PlacementIntent {
            mode: 2,
            numa_node: Some(2),
            max_bytes: 4
        })
    );
    append_field(&mut body, 13, 3, 0, &3u32.to_be_bytes());
    assert_eq!(
        decode_brk2_request(&body, Limits::default()),
        Err(Error::Duplicate)
    );
}

#[test]
fn bounded_unknown_fields_and_every_truncation() {
    let mut body = valid_brk2();
    for id in 100..4188 {
        append_field(&mut body, id, 9, 0, &[]);
    }
    assert!(decode_brk2_request(&body, Limits::default()).is_ok());
    append_field(&mut body, 4188, 9, 0, &[]);
    assert_eq!(
        decode_brk2_request(&body, Limits::default()),
        Err(Error::Limit)
    );

    let body = valid_brk2();
    for n in 0..body.len() {
        assert!(decode_brk2_request(&body[..n], Limits::default()).is_err());
    }
}

#[test]
fn brk2_response_matches_legacy_envelope() {
    let response = Response {
        task_id: b"t",
        status: Status::Ok,
        selected_gpu: -1,
        latency_ms: 9,
        result: b"abc",
        error: b"",
        backend: Backend::Cpu,
        telemetry: None,
        locality_placement: None,
    };
    let mut expected = unhex("42524b3202000020000400050102030405060708000000020001000000000048");
    expected.extend(unhex(
        "0001080000000001740002010000000001000003050000000008ffffffffffffffff00040400000000080000000000000009000509000000000361626300060800000000000007080000000003637075",
    ));
    // Envelope payload length is calculated independently from the fixture.
    let payload_size = (expected.len() - 32) as u32;
    expected[28..32].copy_from_slice(&payload_size.to_be_bytes());
    assert_eq!(
        encode_brk2_response(&response, 0x0102_0304_0506_0708, Limits::default()).unwrap(),
        expected
    );
}
