// SPDX-License-Identifier: MIT
#include "wasm_handoff_http_server.h"

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <openssl/ssl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ssl = asio::ssl;
using tcp = asio::ip::tcp;
using namespace nvlink::broker::wasm_handoff;

#define CHECK(x) do { if (!(x)) throw std::runtime_error("CHECK failed: " #x); } while (false)

static void command(const std::string& value) {
    if (std::system(value.c_str()) != 0)
        throw std::runtime_error("test certificate generation command failed");
}

static std::string fingerprint(const std::filesystem::path& certificate) {
    const auto output = certificate.string() + ".fingerprint";
    command("openssl x509 -in '" + certificate.string() +
            "' -noout -fingerprint -sha256 > '" + output + "'");
    std::ifstream in(output);
    std::string line;
    std::getline(in, line);
    const auto equals = line.find('=');
    CHECK(equals != std::string::npos);
    std::string value = line.substr(equals + 1);
    value.erase(std::remove(value.begin(), value.end(), ':'), value.end());
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    CHECK(value.size() == 64);
    return value;
}

static unsigned request(std::uint16_t port, const std::filesystem::path& ca,
                        const std::filesystem::path& client_cert,
                        const std::filesystem::path& client_key,
                        const std::string& domain, bool attach_certificate = true) {
    asio::io_context io;
    ssl::context context(ssl::context::tls_client);
    context.load_verify_file(ca.string());
    context.set_verify_mode(ssl::verify_peer);
    ssl::stream<beast::tcp_stream> stream(io, context);
    // Bound every network operation so a broken handshake or response fails
    // with a useful test error instead of consuming the whole CTest timeout.
    beast::get_lowest_layer(stream).expires_after(std::chrono::seconds(5));
    if (attach_certificate) {
        stream.set_verify_callback(ssl::host_name_verification("localhost"));
        stream.native_handle();
        if (SSL_use_certificate_file(stream.native_handle(), client_cert.c_str(), SSL_FILETYPE_PEM) != 1 ||
            SSL_use_PrivateKey_file(stream.native_handle(), client_key.c_str(), SSL_FILETYPE_PEM) != 1)
            throw std::runtime_error("could not load test client identity");
    }
    if (SSL_set_tlsext_host_name(stream.native_handle(), "localhost") != 1)
        throw std::runtime_error("could not set test SNI");
    stream.next_layer().connect(tcp::endpoint(asio::ip::make_address("127.0.0.1"), port));
    stream.handshake(ssl::stream_base::client);

    http::request<http::string_body> req{http::verb::post, "/v1/wasm-handoff/prepare", 11};
    req.set(http::field::host, "localhost");
    req.set(http::field::content_type, "application/json");
    req.set("X-Yukki-Domain", domain);
    req.set("X-Yukki-Handoff-Contract", "wasm-handoff/1");
    req.body() = "{}";
    req.prepare_payload();
    http::write(stream, req);
    beast::flat_buffer buffer;
    http::response<http::string_body> response;
    http::read(stream, buffer, response);
    boost::system::error_code ignored;
    stream.shutdown(ignored);
    return response.result_int();
}

int main() {
    const auto dir = std::filesystem::temp_directory_path() /
        ("overhauled-handoff-live-" + std::to_string(::getpid()));
    try {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        const auto ca = dir / "ca.pem";
        const auto ca_key = dir / "ca.key";
        const auto server_key = dir / "server.key";
        const auto server_csr = dir / "server.csr";
        const auto server_cert = dir / "server.pem";
        const auto client_key = dir / "client.key";
        const auto client_csr = dir / "client.csr";
        const auto client_cert = dir / "client.pem";
        const auto ext = dir / "server.ext";
        {
            std::ofstream f(ext);
            f << "subjectAltName=DNS:localhost,IP:127.0.0.1\n"
                 "extendedKeyUsage=serverAuth\n";
        }
        const std::string base = "openssl req -new -newkey rsa:2048 -nodes ";
        command("openssl req -x509 -newkey rsa:2048 -nodes -keyout '" + ca_key.string() +
                "' -out '" + ca.string() + "' -subj /CN=HandoffTestCA -days 1");
        command(base + "-keyout '" + server_key.string() + "' -out '" + server_csr.string() +
                "' -subj /CN=localhost");
        command("openssl x509 -req -in '" + server_csr.string() + "' -CA '" + ca.string() +
                "' -CAkey '" + ca_key.string() + "' -set_serial 1 -out '" +
                server_cert.string() + "' -days 1 -extfile '" + ext.string() + "'");
        command(base + "-keyout '" + client_key.string() + "' -out '" + client_csr.string() +
                "' -subj /CN=yuKKi-test-node");
        // The ephemeral test CA signs exactly two certificates. Explicit,
        // distinct serials avoid OpenSSL-version-specific serial-file handling.
        command("openssl x509 -req -in '" + client_csr.string() + "' -CA '" + ca.string() +
                "' -CAkey '" + ca_key.string() + "' -set_serial 2 -out '" +
                client_cert.string() + "' -days 1");

        TrustStore sender_trust, publisher_trust;
        ReplayGuard replay(32);
        Ed25519PrivateKey receipt_private{};
        Ed25519Signer receipt_signer("receipt-key", "overhauled", "test", receipt_private);
        HandoffPolicy policy; // Runtime remains unavailable: activation fails closed.
        HandoffReceiver receiver(sender_trust, publisher_trust, replay, policy, receipt_signer);

        HandoffHttpServerConfig config;
        config.bind_address = "127.0.0.1";
        config.port = 0;
        config.server_certificate_chain_file = server_cert.string();
        config.server_private_key_file = server_key.string();
        config.client_ca_file = ca.string();
        config.client_domains.push_back({fingerprint(client_cert), "tenant-test",
                                         "yukki-issuer", "node-test", "deployment-key"});
        config.connection_workers = 2;
        config.maximum_queued_connections = 4;
        HandoffHttpServer server(receiver, config);
        std::thread acceptor([&] { server.run(); });
        const auto port = server.local_port();
        CHECK(port != 0);

        // A valid mTLS client with the wrong tenant header is denied before parsing.
        std::cerr << "checking wrong-domain rejection\\n";
        CHECK(request(port, ca, client_cert, client_key, "tenant-other") == 403);
        // The correctly bound identity reaches the typed request parser; malformed
        // JSON is rejected as 400, proving the live TLS/HTTP route is connected.
        std::cerr << "checking authenticated request parsing\\n";
        CHECK(request(port, ca, client_cert, client_key, "tenant-test") == 400);
        std::cerr << "stopping listener\\n";
        server.stop();
        acceptor.join();
        std::cerr << "listener stopped\\n";
        std::filesystem::remove_all(dir);
        std::cout << "live TLS 1.3 mTLS ingress checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        std::filesystem::remove_all(dir);
        return 1;
    }
}
