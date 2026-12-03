// SPDX-License-Identifier: MIT
#include "wasm_handoff_http_server.h"

#include <cassert>
#include <string>

using namespace nvlink::broker::wasm_handoff;

int main() {
    TrustStore sender_trust;
    TrustStore publisher_trust;
    ReplayGuard replay(64);
    Ed25519PrivateKey private_key{};
    Ed25519Signer receipt_signer("receipt-key", "overhauled", "receiver", private_key);
    HandoffPolicy policy;
    HandoffReceiver receiver(sender_trust, publisher_trust, replay, policy, receipt_signer);

    HandoffHttpServerConfig config;
    config.server_certificate_chain_file = "not-opened.pem";
    config.server_private_key_file = "not-opened.key";
    config.client_ca_file = "not-opened-ca.pem";

    auto rejected = [&](const HandoffHttpServerConfig& candidate) {
        try {
            HandoffHttpServer server(receiver, candidate);
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };

    // A listener without an explicit certificate-to-tenant map is never valid.
    assert(rejected(config));

    // Invalid fingerprints and incomplete Ed25519 identity bindings are rejected
    // before the server attempts to load any configured certificate files.
    config.client_domains.push_back({"not-a-fingerprint", "tenant-a",
                                     "tenant-a-issuer", "node-17", "tenant-a-key"});
    assert(rejected(config));

    config.client_domains.clear();
    config.client_domains.push_back({std::string(64, '0'), "tenant-a", "",
                                     "node-17", "tenant-a-key"});
    assert(rejected(config));

    config.client_domains.clear();
    config.client_domains.push_back({std::string(64, '0'), "../tenant",
                                     "tenant-a-issuer", "node-17", "tenant-a-key"});
    assert(rejected(config));
    return 0;
}
