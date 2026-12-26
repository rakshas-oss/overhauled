# Media transport interoperability

> **Plain-language guide:** RTP carries time-sensitive stream packets and RTCP reports on delivery. YKRF/1 identifies a project-specific media fragment format. See the [glossary of abbreviations and terms](GLOSSARY.md).

Overhauled exposes a standalone `Overhauled::media_transport` packet codec.
It is intentionally separate from broker scheduling and worker composition.

## Rust migration preview

In 1.22.0, the opt-in native Linux Rust core supports MED1 and YKRF header encoding and borrowed decoding, and RTP packet decoding. Existing C++ RTP encoding, RTCP reports and bounded fragment reassembly remain native. Wire identities, size limits and caller ownership are unchanged. See [migration scope](RUST_MIGRATION.md).

## RTP packet model

The library encodes and decodes RTP version 2 packets, including the marker and
payload-type fields, 16-bit sequence number, 32-bit timestamp, SSRC, up to 15
CSRC identifiers, RFC 3550 header extensions, and bounded packet padding.
The default datagram ceiling is 1,200 bytes. Parsing rejects truncated CSRC
lists, malformed extension lengths, invalid padding and unsupported versions.

## YKRF/1 payload envelope

YuKKi-OS uses a dynamically negotiated RTP payload type for YKRF/1. Each
payload carries the magic `YKRF`, version 1, reserved flags, a 32-bit byte
offset, a 32-bit complete-frame length and a non-empty fragment. The RTP marker
bit marks the final fragment. The reassembled frame is the complete YKMC v1
record; on the Overhauled side it can instead be a MED1 v1 record when a caller
uses that adapter. The transport codec does not transcode media.

YKRF/1 is a project-specific envelope, not a standardized H.264, H.265, Opus or
AV1 RTP payload format. Codec-specific packetizers and browser playback
therefore remain separate implementations.

## Bounded receiver reassembly

`YkrfReassembler` accepts decoded RTP packets and reconstructs one complete
YKRF frame per instance. It supports out-of-order fragment arrival and treats
an exact retransmission with the same RTP sequence number as idempotent while
the frame is still being assembled. It rejects conflicting sequence reuse,
overlapping byte ranges, inconsistent
SSRC/timestamp/frame length, incorrect marker placement and frames beyond the
configured byte ceiling. The default maximum is bounded at construction; the
fragment count is capped at 512. Applications should use one reassembler per
active RTP source/frame lane and apply their own session lifecycle and timeout
policy. It is not a multi-frame jitter buffer or congestion controller.

## RTCP

`encode_sender_report` emits a compound RTCP Sender Report followed by an SDES
CNAME chunk. Receiver reports can be parsed into loss, extended-sequence,
jitter, LSR and DLSR fields. The parser validates packet length and signed
24-bit cumulative loss. These routines do not implement feedback-driven rate
control, RTSP session signaling, SRTP/key management, or congestion control.

## Build and test

The target is CPU-only, standalone, installed with the project headers, and
does not add a broker opcode or runtime worker:

```sh
cmake -S . -B build -DBUILD_TESTING=ON -DBUILD_BROKER=OFF -DENABLE_CUDA=OFF
cmake --build build --target rtp_transport_test --parallel
ctest --test-dir build --output-on-failure -R '^rtp_transport_test$'
```

The conformance test includes a fixed RTP vector also used by YuKKi-OS,
header-extension and padding checks, YKRF fragment bounds, compound RTCP
sender-report generation, and malformed receiver-report lengths.
