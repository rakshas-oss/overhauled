# Distributed crawler frontier — crawl-fabric/1

Overhauled can coordinate a bounded crawler frontier for YuKKi-OS worker
nodes. The service is opt-in and separate from the BRK1/BRK2 broker listener
and the WASM artifact-handoff service.

## Responsibility split

YuKKi-OS remains the only web-fetch authority. It canonicalizes and allowlists
URLs, resolves and pins public DNS answers, evaluates robots.txt, enforces
request pacing and redirect refusal, performs HTTP/HTTPS fetches, and passes
bounded document bytes to its YCR1/YCE1 processors.

Overhauled owns a shared URL frontier when enabled. It provides atomic
canonical-URL deduplication, bounded pending and in-flight queues, short-lived
fenced leases, per-host lease-assignment pacing, attempt ceilings and lease
expiry/reassignment. It does not fetch URLs or provide guest code network
access.

Overhauled's separate CrawlWorkerDispatchAdapter lets an application claim
prepared work from an in-process CrawlFrontier and submit a callback to the
existing ClassWorkerPool. That path preserves worker-class isolation,
CPU-group/NUMA queue selection and WorkerAdmissionBudget. The callback is
application supplied and must operate on already-authorized bounded data.
It must not treat a URL lease as permission to perform network fetching.

## Build

The frontier core and worker adapter are built with the broker. The remote
mTLS endpoint and Linux service bootstrap are optional:

~~~sh
cmake -S . -B build-crawl \
  -DBUILD_BROKER=ON \
  -DENABLE_CUDA=OFF \
  -DENABLE_TENSORRT=OFF \
  -DENABLE_CRAWL_FABRIC_HTTP=ON

cmake --build build-crawl --target crawl_frontier_httpd --parallel 2
ctest --test-dir build-crawl --output-on-failure
~~~

The TLS endpoint library can be embedded by an application on supported
platforms. The supplied standalone crawl_frontier_httpd bootstrap is Linux
only and is compiled only when ENABLE_CRAWL_FABRIC_HTTP is enabled.

## Protected service configuration

Create a JSON configuration file owned by the service account with mode 0600.
The bootstrap refuses symlinks, non-regular files, wrong ownership, group/world
permissions and files larger than 1 MiB.

~~~json
{
  "frontier": {
    "allowed_domains": ["example.org"],
    "max_pending": 1000,
    "max_inflight": 32,
    "max_unique_urls": 1000,
    "max_depth": 2,
    "max_links_per_page": 128,
    "max_attempts": 3,
    "lease_ttl_ms": 30000,
    "per_domain_delay_ms": 500,
    "max_total_bytes": 67108864
  },
  "tls": {
    "bind_address": "10.20.0.10",
    "port": 19444,
    "server_certificate_chain_file": "/etc/overhauled/crawl-server.pem",
    "server_private_key_file": "/etc/overhauled/private/crawl-server.key",
    "client_ca_file": "/etc/overhauled/yukki-client-ca.pem",
    "connection_workers": 32,
    "maximum_queued_connections": 64,
    "socket_timeout_seconds": 15,
    "maximum_requests_per_connection": 256
  },
  "clients": [
    {
      "certificate_sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
      "tenant": "tenant-a",
      "worker_id": "yukki-node-01"
    }
  ]
}
~~~

The values above are an example. Replace the certificate fingerprint with
the lowercase, colon-free SHA-256 fingerprint of the exact client leaf
certificate. Each entry binds one certificate to one tenant and worker ID.
All entries in one server instance must use the same tenant; deploy a separate
frontier instance for another tenant. Worker IDs and tenant names are limited
to 128 ASCII letters, digits, dot, underscore or hyphen.

Set max_unique_urls to the intended cluster-wide distinct-URL ceiling, not
just an individual worker's local max-pages setting. Retries consume
additional lease attempts but do not create additional unique URLs. Keep
max_pending no larger than max_unique_urls. max_inflight bounds all currently active leases.
The default lease time is 30 seconds; YuKKi clients renew active leases every
10 seconds. For a custom lease time, configure the YuKKi client renewal
interval to less than one third of that duration.

Start the service under a dedicated unprivileged account:

~~~sh
install -d -m 0700 /etc/overhauled/private
install -o overhauled -g overhauled -m 0600 crawl-frontier.json \
  /etc/overhauled/crawl-frontier.json
sudo -u overhauled ./build-crawl/crawl_frontier_httpd \
  /etc/overhauled/crawl-frontier.json
~~~

Bind only a private interface or loopback behind a trusted TLS terminator.
Firewall the port to provisioned YuKKi worker nodes. Protect the TLS private
key and configuration using the same service-account permissions. The
standalone process handles signals and drains its bounded connection workers
on shutdown.

## HTTP contract

Contract identifier: crawl-fabric/1. Every request is POST with
application/json, a bounded Content-Length no larger than 16 KiB, and the
headers X-Yukki-Domain and X-Crawl-Fabric-Contract. Chunked transfer,
Expect, compressed request bodies and unknown routes are rejected.

The endpoint requires TLS 1.3 and a client certificate validated by the
configured CA. The certificate's SHA-256 fingerprint selects the tenant and
worker ID. X-Yukki-Domain must match the certificate-derived tenant; the
header alone is never authentication.

| Route | Purpose |
|---|---|
| /v1/crawl-frontier/enqueue | Add one canonical allowlisted URL and depth |
| /v1/crawl-frontier/enqueue-batch | Atomically add up to eight canonical URLs at one depth |
| /v1/crawl-frontier/claim | Claim one URL lease, with a bounded wait of up to 5 seconds |
| /v1/crawl-frontier/complete | Complete the current lease |
| /v1/crawl-frontier/fail | Fail or retry a lease |
| /v1/crawl-frontier/renew | Extend an active lease |
| /v1/crawl-frontier/snapshot | Read bounded frontier counters |

The claim response distinguishes a temporarily idle frontier from a completed
one. A null lease with done=false means other workers may still be fetching
and can enqueue more URLs; clients must keep waiting. A null lease with
done=true means there are no pending or in-flight leases.

Batch enqueue checks all supplied URLs and queue capacity before mutating the
frontier. A queue-full response inserts none of that batch; clients may submit
a smaller batch or let the bounded frontier advance. The request contract has
no arbitrary callback, executable payload or download URL. The coordinator
returns a canonical URL that the YuKKi host must normalize again and validate
through its ordinary fetch pipeline.


## Coordinating remote YuKKi hosts

For multi-host crawls, use a seed phase followed by worker-only processes.
This prevents a worker from deciding that the frontier is finished before
another host has submitted its root seeds.

First, provision a seeder certificate and run the seeding phase once:

~~~sh
yukki_crawl --seed https://example.org/ --allow-domain example.org \
  --wasm /opt/yukki/yukkios_crawler_wasm.wasm \
  --coordinator-url https://crawl-coordinator.internal:19444 \
  --coordinator-identity /etc/yukki/crawl-client.pem \
  --coordinator-ca /etc/yukki/overhauled-ca.pem \
  --tenant tenant-a --worker-id yukki-seeder-01 \
  --frontier-seed-only
~~~

After seeding succeeds, start worker-only processes on each YuKKi host using
unique client-certificate bindings:

~~~sh
yukki_crawl --allow-domain example.org \
  --wasm /opt/yukki/yukkios_crawler_wasm.wasm \
  --coordinator-url https://crawl-coordinator.internal:19444 \
  --coordinator-identity /etc/yukki/crawl-worker.pem \
  --coordinator-ca /etc/yukki/overhauled-ca.pem \
  --tenant tenant-a --worker-id yukki-node-01 \
  --frontier-worker-only --fabric-workers 8 --concurrency 8 \
  --max-pages 10000
~~~

Each worker claims URL leases and fetches them locally through the YuKKi
security pipeline. The coordinator's max_unique_urls is the total distinct-URL frontier cap;
set it to the intended global unique-page limit. Retries can add additional
lease attempts for a URL without increasing this distinct-URL count. The YuKKi CLI max-pages
value limits each process's own number of completed leases, not the total
cluster page count. Keep all participating worker policies aligned.

## Lease and failure semantics

Each URL is admitted once into the unique-URL map. A lease contains the URL,
depth, certificate-bound worker ID, attempt number and an opaque 128-bit
operating-system-CSPRNG token. Complete, fail and renew require the current
token and matching worker identity. A stale lease is rejected after expiry
or reassignment.

Retryable failures are requeued until max_attempts. Permanent failures stay
in the deduplication set and are not hot-looped. Lease expiry requeues work
within the pending cap or marks it failed if retry/queue bounds are exhausted.
This is at-least-once work leasing; it does not promise exactly-once
execution. Applications with side effects must be idempotent.

The frontier is currently in-memory. Restarting the service loses queued
entries, completed/dedup state and active leases. There is no persistent
checkpoint, peer replication or restart-safe transaction log in crawl-fabric/1.

## Worker-pool integration

The native adapter is built into broker_service:

~~~cpp
#include "crawl_worker_dispatch.h"

// Create CrawlFrontier from an operator-validated CrawlFrontierConfig.
// Use the existing ClassWorkerPool and WorkerAdmissionBudget owned by the
// embedding Overhauled service.
nvlink::crawler::CrawlWorkerDispatchAdapter adapter(frontier, worker_pool);

adapter.claim_and_dispatch(
    "overhauled-worker-01",
    std::chrono::milliseconds(250),
    nvlink::broker::WorkerClass::Throughput,
    retained_payload_bytes,
    admission_budget,
    std::nullopt,
    std::nullopt,
    [](const nvlink::crawler::CrawlLease& lease,
       const nvlink::broker::WorkerExecutionContext& context) {
        // Run a bounded, application-supplied transformation over data that
        // was already admitted and prepared by an authorized host component.
        // Do not fetch lease.url here.
        return nvlink::crawler::CrawlWorkOutcome::Completed;
    });
~~~

Use the existing worker classes according to task semantics. Throughput is
for ordinary bounded transformations; RealtimeSpatial may be used for
deadline-bearing spatial work; Inference requires a supported inference
profile and concrete executor. Keep the existing admission budget active so
the crawl queue cannot bypass process-wide request and retained-payload caps.
The adapter maintains a shared heartbeat thread for all leases it has
dispatched. It renews queued and executing tasks before their bounded lease
expiry, then removes each lease after its terminal transition. Applications
using CrawlFrontier directly, or YuKKi clients using the HTTP API, must still
renew their own leases.

The adapter does not automatically transfer raw HTML from YuKKi to Overhauled.
It schedules application-supplied callbacks against locally prepared data.
If an application submits document-derived data, it must apply a separate
data minimization, tenant authorization, payload-size and idempotency policy.
The browser crawler and fetch/extraction data path do not need an Overhauled
broker hop.

## Limits and performance

- The normal YuKKi Crawler::crawl() path is unchanged and incurs no frontier
  lock, coordinator request, payload serialization or broker round-trip.
- Local YuKKi multi-worker mode coordinates in-process. Remote YuKKi mode adds
  coordinator HTTP requests for lease claim, renewal and completion/failure.
  It is intended for multi-host scale-out; a single-host crawl should normally
  keep the original path or use local frontier mode.
- Per-host spacing is applied when leases are assigned. Each YuKKi node still
  enforces its own per-host request gate immediately before network fetch.
  DNS resolution, robots checks and network variance mean cross-node HTTP
  start times are approximate rather than a hard real-time rate guarantee.
- YuKKi enforces its configured max_total_bytes independently on each worker
  node. The remote HTTP protocol does not accept byte-reservation updates or
  make a network round-trip per response chunk, so it does not claim an
  aggregate downloaded-byte quota across all remote nodes. The C++ core has an
  in-process byte reservation counter for embedded applications, but that
  counter is not a distributed quota and is not reported by the HTTP snapshot.
  The coordinator's unique-URL and in-flight lease caps are cluster-wide.
- The coordinator does not change BRK1/BRK2 framing, Wasmtime module
  lifecycle, NXR1/MED1/WSM1 payloads, or the GPU/NPU dispatch semantics.

See YuKKi-OS [distributed crawler fabric](https://github.com/rakshas-oss/YuKKi-OS/blob/main/docs/DISTRIBUTED_CRAWLER_FABRIC.md).
