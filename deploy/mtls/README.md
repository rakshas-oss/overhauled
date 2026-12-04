# Overhauled broker mTLS sidecar profile

These examples terminate mutually authenticated TLS 1.3 in stunnel while
keeping the existing BRK1/BRK2 byte protocol unchanged. They are a deployable
network boundary, not an in-process TLS implementation.

## Listener topology

- Overhauled listens only on loopback at 127.0.0.1:19091.
- The server-side stunnel accepts mTLS on TCP 9090 and forwards to the
  loopback broker.
- The YuKKi-side stunnel listens only on 127.0.0.1:19090 and establishes
  mTLS to the server-side stunnel.
- YuKKi-OS connects to the local sidecar endpoint, never to the remote raw
  broker listener.

Start the broker with:

```sh
broker_server 19091 --bind-address 127.0.0.1 --require-mtls-proxy
```

Configure the YuKKi-OS process with:

```sh
YUKKI_GPU_BROKER_ENDPOINT=127.0.0.1:19090
YUKKI_GPU_REQUIRE_MTLS_PROXY=true
YUKKI_GPU_MAX_CONNECTIONS=16
```

The strict proxy setting rejects a non-loopback or non-numeric socket
endpoint. It ensures the application uses a local TLS terminator; it does
not itself create or inspect the TLS session.

## Certificate requirements

Use a dedicated server CA and client CA where practical. The server certificate
must identify broker.example.net in its SAN. Each YuKKi node must receive a
distinct client certificate and private key. The server-side chain verification
requires a trusted client certificate; client-side chain verification plus
hostname checking validates the server chain and service identity. Both configs
require TLS 1.3.

Do not store private keys, CA private keys, or production certificates in the
repository. Protect the key files with restrictive filesystem permissions.
Use an overlapping trust bundle during planned certificate rotation; validate
the new certificate before removing the old trust anchor. Firewall the raw
broker port 19091 so only loopback can reach it, and do not expose the
client-side plaintext port 19090 to any non-loopback interface.

Validate the installed stunnel version and configuration syntax before
deployment:

```sh
stunnel -version
stunnel -test deploy/mtls/server.conf
stunnel -test deploy/mtls/client.conf
```

The exact binary/package command may vary by distribution.

## Security boundary and remaining integration

The mTLS proxy authenticates the network peer and protects BRK1/BRK2 traffic
in transit. It is the deployment-sidecar boundary for the raw broker TCP
listener; stunnel does not pass its peer certificate fingerprint into the
broker, and this profile does not bind that identity to a signed handoff
sender.

The separate v1.13.0 `ENABLE_WASM_HANDOFF_HTTP` service uses its own native
TLS 1.3 listener for the prepare/chunks/activate endpoints. That listener
validates the client certificate, maps its leaf fingerprint to a tenant and
expected Ed25519 sender tuple, and then passes the authenticated typed request
to the handoff receiver. Do not assume the stunnel profile and the handoff
HTTPS listener are one shared listener or one identity-propagation path.

The broker's nonce journal can persist replay decisions when a journal path is
configured, but prepared artifacts, active-release state and runtime state
remain process-local. This profile does not provide restart-safe artifact
staging or a distributed activation transaction.
