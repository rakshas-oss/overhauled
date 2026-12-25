# Native mTLS HTTPS ingress for authenticated WASM handoff

> **Plain-language guide:** WebAssembly is portable executable code, and mTLS authenticates both connection endpoints. A trusted connection or signed artifact still has separate authorization requirements. See the [glossary of abbreviations and terms](GLOSSARY.md).

This opt-in adapter exposes the existing `HandoffReceiver` state machine to YuKKi-OS `MtlsHandoffTransport` through the three v1 POST routes: `/v1/wasm-handoff/prepare`, `/v1/wasm-handoff/chunks`, and `/v1/wasm-handoff/activate`.

Enable with `-DENABLE_WASM_HANDOFF=ON -DENABLE_WASM_HANDOFF_HTTP=ON`. It uses Boost.Beast for HTTP framing, Boost.JSON for parsing, and OpenSSL for TLS 1.3 and certificate verification. No custom JSON parser is introduced.

## Tenant and transport authentication

The listener requires a client certificate issued by the configured client CA. TLS 1.3 is the minimum protocol. Each provisioned client leaf certificate is bound by its SHA-256 fingerprint to exactly one configured user-domain identifier. The certificate binding also pins the exact signed Ed25519 sender issuer, subject and key ID. Each request must match both the certificate-derived domain and its provisioned signer tuple. The `X-Yukki-Domain` header must match the certificate-derived mapping; the header alone never authenticates a tenant. Provision a new fingerprint during certificate rotation before removing the old binding.

After transport authentication, the adapter validates the contract version and endpoint-specific request framing, parses the signed envelope, reconstructs typed requests, and passes them to `HandoffReceiver`. The receiver independently checks Ed25519 sender identity, publisher provenance, audience, lifetime, replay state, artifact digests and runtime policy. TLS identity does not replace envelope signatures.

Request bodies are bounded before body allocation: prepare 1 MiB, chunks 6 MiB, activation 16 KiB; headers are limited to 16 KiB. Compression and `Expect` are rejected. The listener has a fixed connection worker count (1–64) and bounded pending-session queue (1–128). Each accepted session reserves 32 MiB from the dedicated handoff executor's 1 GiB retained-memory budget, covering the bounded HTTP body, parsed JSON representation, decoded chunk and TLS/session state. This caps admitted sessions at 32 even when the configured worker/queue limits are higher; the executor also rejects when its task limit is reached. Saturated admission closes new sockets without making broker or crawler workers wait. Socket send/receive timeouts are configured per connection; each connection is capped at 256 requests by default.

## Embedding

The adapter is a library component, not a second BRK listener. Construct the sender/publisher trust stores, replay guard, receipt signer, and `HandoffReceiver` in the host process. If Wasmtime runtime composition is enabled, bind policy callbacks through `WasmHandoffRuntimeBridge` before constructing the receiver. Then:

```cpp
HandoffHttpServerConfig config;
config.bind_address = "127.0.0.1";
config.port = 19443;
config.server_certificate_chain_file = "/etc/overhauled/handoff-server.pem";
config.server_private_key_file = "/etc/overhauled/private/handoff-server.key";
config.client_ca_file = "/etc/overhauled/yukki-client-ca.pem";
config.client_domains.push_back({
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
    "tenant-a",
    "tenant-a-deployment-issuer",
    "node-17",
    "tenant-a-deployment-key"
});
config.connection_workers = 4;
config.maximum_queued_connections = 64;
HandoffHttpServer server(receiver, config);
server.run(); // blocking accept loop; call server.stop() to shut down
```

The fingerprint is lowercase, colon-free SHA-256 of the client leaf certificate. Bind only a private interface or loopback behind a trusted network boundary; firewall the port. Do not expose the unauthenticated BRK TCP listener as a substitute.

## Build

```sh
sudo apt-get install -y libboost-json-dev libboost-dev libssl-dev cmake g++
cmake -S . -B build-handoff -DENABLE_CUDA=OFF -DENABLE_WASM_HANDOFF=ON -DENABLE_WASM_HANDOFF_HTTP=ON
cmake --build build-handoff --target broker_service --parallel 2
```

This adapter connects HTTP/mTLS transport to receiver primitives; it does not make prepared artifacts, active releases, replay state, or runtime state durable. It also does not make the shared-Store Wasmtime embedding a hostile multi-tenant sandbox. Use operator-authorized artifacts or a separately supervised process boundary until those runtime isolation guarantees are implemented and qualified.


## Standalone Linux bootstrap

The optional `wasm_handoff_httpd` target provides a Linux service bootstrap. It reads one JSON configuration file containing trust anchors, receipt signing material, TLS paths, replay journal path and certificate-to-domain bindings. The file is opened without following symlinks and must be a regular file owned by the service account with mode `0600`; group/world access is rejected. Private keys are never accepted on the command line.

Build with `cmake --build build-handoff --target wasm_handoff_httpd`. Run it as a dedicated unprivileged service account and protect the TLS key and replay-journal directory with the same account-level permissions. The JSON schema requires `tls` (bind address, port, certificate chain, private key, client CA, optional worker/queue bounds), `replay_journal`, `sender_keys`, `publisher_keys`, `receipt_signer`, and `client_domains`. Sender keys require issuer, subject, key ID, audience `overhauled`, and a 32-byte public key encoded as 64 hex characters. Publisher keys use audience `wasm-artifact-publisher`; the receipt signer private key is 32 bytes encoded as 64 hex characters. Each client-domain entry binds a leaf-certificate SHA-256 fingerprint to the user domain and exact sender issuer, subject and key ID.

The bootstrap deliberately installs no runtime activation callback and marks Wasmtime unavailable, so it cannot activate workloads. A separately supervised runtime adapter is required before deployment activation is enabled. This bootstrap is Linux-only; the listener library remains independently embeddable on supported platforms.


## Trust boundaries and adversarial request handling

Treat ingress authentication as two independent layers:

1. **Transport principal:** TLS 1.3 validates the peer certificate against the configured client CA. The configured SHA-256 fingerprint of that exact leaf certificate selects one user-domain binding and an expected sender issuer, subject and key ID.
2. **Artifact principal:** the signed deployment envelope and publisher attestation are still verified by HandoffReceiver. TLS certificate possession does not authorize arbitrary artifacts, and a valid Ed25519 deployment signature does not bypass the certificate-to-domain mapping.

The X-Yukki-Domain header is an assertion to compare with the certificate-derived tenant mapping, not a bearer credential. Never authorize a request solely from this header, the source IP, SNI or a successfully completed TLS handshake. Do not reuse one client certificate for unrelated tenants. Provision a new leaf-certificate fingerprint and matching signer tuple before certificate rotation; remove the old binding only after the old client has been drained. This configuration uses a static fingerprint map. Do not assume automated CRL/OCSP lookup, dynamic identity discovery or immediate revocation unless the deployment adds and separately validates those controls.

The HTTP parser accepts only endpoint-specific typed fields, rejects missing and unknown keys, enforces expected JSON types and bounds encoded/decoded data before handing typed requests to the receiver. Unsupported contract versions, compressed requests and Expect are rejected. Keep endpoint limits synchronized with source constants and tests; do not raise them based only on average payload size. A valid Content-Length does not make a request trustworthy.

## Deployment and credential lifecycle

- Keep the listener on loopback or a private interface behind a firewall and an authenticated network boundary. The default bind is 127.0.0.1:19443. Do not expose it directly to the public internet.
- Protect the server private key, client CA and sender/publisher trust stores with least-privilege filesystem permissions. For the standalone Linux bootstrap, the JSON config must be a regular file owned by the service identity, opened without following symlinks, and mode 0600; private keys must not be placed on command lines.
- Use a dedicated service identity. Rotate TLS keys and certificates with overlap: add new server/client trust and fingerprint mappings, verify the new path, then remove old credentials. Rotate Ed25519 sender and publisher keys separately from TLS certificates.
- Restrict port reachability at the network edge. Application admission limits do not protect against volumetric denial of service that saturates the host network link.
- Use a private CA and issue distinct client identities. Keep tenant/domain and signer mappings explicit and reviewed; avoid wildcard or catch-all mappings.
- Drain clients, stop accepting new connections, observe executor/session counts, and only then replace trust material or restart the service.

## Transaction, retry and durability semantics

Prepare, chunk transfer and activate form a signed deployment transaction, not an ordinary idempotent REST workflow. The receiver enforces message lifetime, replay, offsets, digests, publisher provenance and runtime policy. A sender that loses a connection after sending an activate request cannot infer from the timeout whether activation committed. Do not automatically replay activation with a new message identifier or assume that a transport retry is safe; reconcile using the signed receipt and the receiver's authoritative deployment state before starting another transaction.

The receiver's replay guard may be configured with a journal, but that does not make staged artifact bytes, prepared sessions, active-release metadata or runtime state durable or transactionally consistent across process restarts. The optional Linux wasm_handoff_httpd bootstrap deliberately has no runtime activation callback and sets Wasmtime unavailable: it can receive and validate handoff requests but cannot activate workloads. The shared-Store Wasmtime embedding is still not a hostile multi-tenant isolation boundary. Use trusted/operator-authorized workloads or a separately supervised, OS-confined process boundary.

This HTTP service is separate from the regular BRK1/BRK2 broker listener. It does not add TLS to BRK TCP, and it does not create a general-purpose network API. Keep broker transport behind its existing trusted-network or authenticated sidecar policy.

## Adversarial rollout checklist

Before enabling the ingress, qualify the built binary and real certificate chain in a disposable environment:

- TLS versions below 1.3, missing client certificates, untrusted issuers, expired certificates, wrong leaf fingerprints and duplicate fingerprint bindings are rejected.
- A valid certificate presented with the wrong tenant header, wrong sender issuer/subject/key ID, wrong audience or unknown trust key is rejected.
- A valid sender signature over an artifact from an untrusted publisher is rejected; signature, publisher provenance, expiry, digest and replay checks remain independently enforced.
- Malformed JSON, unknown fields, wrong scalar types, invalid base64, oversized encoded values, over-limit request bodies, unsupported Content-Encoding, Expect, truncated bodies and unsupported contract versions fail without partial admission.
- Chunk offset gaps/overlaps, wrong chunk digests, altered final flags and mismatched aggregate artifact digests fail closed.
- Replayed nonces/message IDs, expired envelopes and mismatched tenant claims are rejected.
- Queue saturation, worker exhaustion, slow headers/bodies, socket timeouts, excessive requests per connection and repeated connection opens remain bounded and do not consume broker/crawler worker capacity.
- Stop/cancellation during accept, TLS handshake, request parse and receiver execution leaves no orphaned sessions or unbounded retained memory.
- The Linux bootstrap rejects symlinked, non-regular, wrong-owner, group/world-readable or oversized configuration files and never prints private key material.

The checks above are a deployment acceptance matrix, not a claim that every condition is covered by the current automated test suite. The merged live test covers a real TLS 1.3 mTLS connection, rejects a wrong certificate-derived domain, and verifies that a correctly bound tenant reaches typed request parsing. Expand native adversarial tests before broad production exposure.

## Release boundary

The mTLS ingress is included in the published v1.13.0 source release as an opt-in feature; it remains OFF by default. It does not add a BRK listener route or change BRK1/BRK2/WSM1/NXR1/MED1 identities. The standalone Linux `wasm_handoff_httpd` bootstrap has no runtime activation callback and cannot activate workloads. The replay journal covers consumed nonces, not staged artifacts or active runtime state. The v1.13.0 tag has no manually attached binary assets, and external package-manager publication remains separate.
