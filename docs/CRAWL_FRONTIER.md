# Distributed crawler frontier

Overhauled can optionally host a bounded, lease-based frontier coordinator for
multiple YuKKi-OS crawler workers. This is a control-plane service; it does not
fetch URLs, receive page bodies, or replace YuKKi's network and content policy.

## Ownership and data path

- **YuKKi-OS remains the fetch authority.** Each worker validates URLs against
  its explicit allowlist, resolves and pins public DNS answers, evaluates
  robots.txt, applies request pacing and byte/time ceilings, fetches the page,
  and runs the YCR1 WASM extractor locally.
- **Overhauled owns shared crawl coordination.** It atomically deduplicates
  normalized URLs, enforces bounded pending/in-flight/unique limits, applies
  hostname-wide lease spacing, assigns short-lived leases, and requeues work
  after eligible failures or worker lease expiry.
- **Overhauled's existing broker remains the compute tier.** Workloads submitted
  to BRK1/BRK2 still enter its class-aware worker pools and backend dispatcher.
  The frontier does not upload HTML or automatically submit every page to the
  broker. A later analytics step can explicitly send normalized numeric data
  using the existing broker workload contract.

The frontier protocol is HTTPS over TLS 1.3 with client-certificate
authentication. It is not a BRK1/BRK2 extension and adds no BRK wire fields.

## Build

The service is opt-in and leaves the ordinary broker and single-node crawler
builds unchanged. It requires Boost.JSON (Boost 1.75 or newer) and OpenSSL 1.1.1
or newer with TLS support.

~~~sh
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=ON \
  -DENABLE_CRAWL_FRONTIER_HTTP=ON \
  -DBUILD_BROKER=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
~~~

This builds `crawl_frontierd` and the `Overhauled::crawl_frontier` library.
The daemon is a separate process from `broker_server`; it can run beside the
broker on the same host or on a dedicated coordinator host.

## Configure the coordinator

Prepare a server certificate/key and a client CA. Each worker certificate
must be issued by that CA. Obtain the SHA-256 fingerprint of each leaf client
certificate (64 hexadecimal digits, without colons) and bind it to one tenant
and worker ID. One coordinator instance is scoped to exactly one tenant; use
separate coordinator instances and listener endpoints for separate tenants.
Worker IDs must be unique within that coordinator, and each worker should have
its own client certificate/private key.

~~~sh
./build/crawl_frontierd \
  --bind 10.0.0.10 \
  --port 19444 \
  --server-cert frontier-server-chain.pem \
  --server-key frontier-server-key.pem \
  --client-ca crawler-worker-ca.pem \
  --allow-domain example.org \
  --worker-binding 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef,tenant-a,node-01 \
  --worker-binding fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210,tenant-a,node-02 \
  --max-pending 4096 \
  --max-inflight 32 \
  --max-unique 10000 \
  --max-depth 2 \
  --delay-ms 500 \
  --lease-ttl-secs 30
~~~

The server requires TLS 1.3 and a trusted client certificate. The certificate
fingerprint selects the configured worker identity; the request's
`X-Yukki-Domain` header must match that certificate's tenant binding. A worker
cannot claim or complete a lease for a different worker ID. The listener
rejects configurations that mix tenants or repeat a worker identity. Do not
share one client private key across independent worker identities.

Bind to loopback or a private service interface and expose the listener only
through a firewall/private network. Do not put private-key material in a
repository, crawler report, or command line; store it in a protected file or
secret mount.

## Run YuKKi workers

Use matching TLS identity files and coordinator host name (the host name must
match the coordinator certificate). The same allowed-domain list is supplied
to the YuKKi crawler and to the Overhauled coordinator.

~~~sh
cargo run --release --bin yukki_crawl -- \
  --seed https://example.org/ \
  --allow-domain example.org \
  --wasm crawler-wasm/target/wasm32-unknown-unknown/release/yukkios_crawler_wasm.wasm \
  --coordinator-url https://frontier.internal:19444 \
  --coordinator-identity node-01-client.pem \
  --coordinator-ca frontier-server-ca.pem \
  --tenant tenant-a \
  --worker-id node-01 \
  --fabric-workers 8 \
  --concurrency 8 \
  --delay-ms 500 \
  --max-pages 100
~~~

Run additional nodes with their own certificate, worker ID, and the same
coordinator. The first process can seed and work in one run. To separate those
roles, use `--frontier-seed-only` to submit seed URLs, then start workers with
`--frontier-worker-only` (without `--seed`). Both modes still require the
allowed-domain list and extractor WASM artifact on every worker.

For a crawl-wide unique-URL cap, configure coordinator `--max-unique` to the
intended global page ceiling. YuKKi's `--max-pages` is a per-worker report
limit; it is not a shared global counter. A coordinator's unique-URL ceiling
also counts duplicate discoveries only once.

## Lease and failure contract

The versioned contract is `crawl-fabric/1`:

- `enqueue-batch` accepts at most eight URLs per request. Duplicate URLs are
  acknowledged but are not queued a second time.
- `claim` returns one lease with URL, depth, worker ID, attempt number and a
  random fencing token. Empty-but-active frontiers return `done=false`;
  `done=true` is returned only when no pending or in-flight work remains.
- `complete`, `fail` and `renew` require the current lease token and the
  worker identity bound to the mTLS certificate.
- Expired leases are requeued up to the configured attempt ceiling. Old tokens
  cannot complete work after reassignment.
- HTTP 429 distinguishes `queue_full` from `unique_url_limit`; HTTP 409
  rejects a stale/foreign lease; HTTP 403 rejects a worker identity mismatch.

Hostname spacing is applied when the coordinator issues a lease, so independent
nodes cannot bypass the shared per-host schedule. YuKKi continues to enforce
its own local per-domain pacing and robots policy before the fetch.

## Boundedness and operational limits

The coordinator bounds pending URLs (10,000 maximum), in-flight leases (128),
unique URLs (10,000), allowed domains (256), depth (16), and attempts (8).
The HTTP layer caps request bodies at 64 KiB, keeps a fixed connection-worker
pool, limits queued connections, and bounds request count and socket timeouts.
Default values are lower: 4,096 pending, 32 in flight, 10,000 unique URLs,
depth 2, three attempts, a 30-second lease, and 500 ms per-host spacing.

The remote YuKKi client maintains its downloaded-byte counter per process/node;
it does not claim a single aggregate byte budget across all nodes. Configure
each worker's `--max-total-bytes` to its local budget. The coordinator controls
URL and lease admission centrally.

## Performance and compatibility

This feature is opt-in. The default `Crawler::crawl()` path does not construct
a frontier client, open a coordinator connection, serialize page data, or add a
broker hop. Existing URL fetching, DNS pinning, robots enforcement, extraction,
NUMA-assisted local admission, page-memory handling, crawler event delivery,
BRK1/BRK2, NXR1, MED1 and WSM1 remain unchanged.

Distributed mode necessarily adds small mTLS control-plane exchanges for
lease claim/completion and link-batch admission. HTTP keep-alive reuses the
authenticated connection; only URL metadata and lease tokens cross the
coordinator link. Page HTML and extraction bytes stay on the YuKKi worker.
The crawl's actual HTTP fetch, YCR1 extraction and optional YCE1 `--execute-wasm`
page processing run on YuKKi workers, not inside Overhauled. Each worker loads
the operator-approved processor artifact locally; the coordinator neither
distributes WASM modules nor receives processor input/output. YCE1 execution
budgets are local to each YuKKi process. The separate
`CrawlWorkerDispatchAdapter` is available for application-prepared bounded
work, but crawler page jobs are not automatically submitted to it.

## Durability boundary

The coordinator frontier is currently in-memory. Restarting `crawl_frontierd`
loses queued/deduplication state and active leases; workers must reseed after a
restart. This implementation provides bounded distributed coordination while
the coordinator is alive, not durable/resumable crawl history or a replicated
consensus log. Do not treat it as crash-durable job storage.

## Tests

`crawl_frontier_test` covers atomic batch admission, duplicate normalization,
allowlist rejection, multi-worker claims, active-lease completion semantics,
expiry/reassignment fencing, and refusal to start an mTLS listener without
worker certificate bindings. Run the full CTest suite with the build commands
above; add the opt-in feature to every native platform build matrix before
claiming platform qualification.
