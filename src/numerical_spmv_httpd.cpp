// SPDX-License-Identifier: MIT
// Opt-in, stateless, single-connection numerical worker for a trusted numerical plane.
// No broker/crawler listener changes, unauthenticated fallback, or remote code.
#include "numerical_spmv_wire.h"
#include <utility>

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ssl = asio::ssl;
namespace numerical = nvlink::math_fabric::numerical;
using tcp = asio::ip::tcp;
using Stream = beast::ssl_stream<beast::tcp_stream>;
using Clock = std::chrono::steady_clock;
using Error = boost::system::error_code;

bool valid_node(const std::string& value) {
    return !value.empty() && value.size() <= 128 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        });
}

std::string normalize_fingerprint(std::string value) {
    if (value.size() != 64) throw std::invalid_argument("expected 64 hex fingerprint digits");
    for (auto& c : value) {
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'f') || (c >= '0' && c <= '9')))
            throw std::invalid_argument("invalid certificate fingerprint");
    }
    return value;
}

std::string peer_fingerprint(SSL* handle) {
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    X509* cert = SSL_get1_peer_certificate(handle);
#else
    X509* cert = SSL_get_peer_certificate(handle);
#endif
    if (!cert) return {};
    std::array<unsigned char, 32> digest{};
    unsigned int size = 0;
    const int ok = X509_digest(cert, EVP_sha256(), digest.data(), &size);
    X509_free(cert);
    if (ok != 1 || size != digest.size()) return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string out;
    for (auto b : digest) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 15]);
    }
    return out;
}

// Beast timeouts apply to async operations. Each operation shares one absolute
// connection deadline; a slow sender cannot renew the budget byte by byte.
template<class Start>
Error guarded_io(asio::io_context& io, Stream& stream, Clock::time_point deadline,
                 Start start) {
    if (Clock::now() >= deadline) return asio::error::timed_out;
    beast::get_lowest_layer(stream).expires_at(deadline);
    Error result = asio::error::operation_aborted;
    io.restart();
    start(result);
    io.run();
    return result;
}

void serve(asio::io_context& io, tcp::socket socket, ssl::context& tls,
           const std::string& node, const std::string& fingerprint,
           numerical::SpmvBackend backend) {
    Stream stream(std::move(socket), tls);
    const auto deadline = Clock::now() + std::chrono::seconds(30);
    auto err = guarded_io(io, stream, deadline, [&](Error& result) {
        stream.async_handshake(ssl::stream_base::server, [&](Error ec) { result = ec; });
    });
    if (err || SSL_get_verify_result(stream.native_handle()) != X509_V_OK ||
        peer_fingerprint(stream.native_handle()) != fingerprint) return;

    beast::flat_buffer buffer(8192);
    http::request_parser<http::vector_body<std::uint8_t>> parser;
    parser.header_limit(4096);
    parser.body_limit(numerical::kMaxRequestBytes);
    err = guarded_io(io, stream, deadline, [&](Error& result) {
        http::async_read_header(stream, buffer, parser,
            [&](Error ec, std::size_t) { result = ec; });
    });
    if (err) return;
    const auto& header = parser.get();
    const auto declared = parser.content_length();
    const auto requested_node = header["X-Yukki-Numerical-Node"];
    if (header.version() != 11 || header.method() != http::verb::post ||
        header.target() != "/v1/numerical/spmv" ||
        header[http::field::content_type] != "application/octet-stream" ||
        header.count(http::field::content_length) != 1 || !declared ||
        *declared < numerical::kHeaderBytes || *declared > numerical::kMaxRequestBytes ||
        header.count(http::field::transfer_encoding) != 0 ||
        header.count(http::field::content_encoding) != 0 ||
        header.count(http::field::expect) != 0 ||
        header.count("X-Yukki-Numerical-Node") != 1 ||
        std::string(requested_node.data(), requested_node.size()) != node) return;
    const auto profile_count = header.count("X-Yukki-Numerical-Backend");
    const auto requested_profile = header["X-Yukki-Numerical-Backend"];
    if (profile_count > 1 ||
        (profile_count == 1 && requested_profile != numerical::backend_name(backend)) ||
        (profile_count == 0 && backend != numerical::SpmvBackend::cpu)) return;
    err = guarded_io(io, stream, deadline, [&](Error& result) {
        http::async_read(stream, buffer, parser,
            [&](Error ec, std::size_t) { result = ec; });
    });
    if (err || !parser.is_done()) return;
    const auto& body = parser.get().body();
    std::vector<std::uint8_t> response_bytes;
    const auto status = numerical::execute_spmv_frame(body.data(), body.size(), response_bytes, backend);
    if (Clock::now() >= deadline) return;
    http::response<http::vector_body<std::uint8_t>> response{
        status == numerical::WireStatus::ok ? http::status::ok :
        (status == numerical::WireStatus::resource_failure ||
         status == numerical::WireStatus::backend_unavailable) ? http::status::service_unavailable :
        http::status::bad_request, 11};
    response.set(http::field::content_type, "application/octet-stream");
    if (status == numerical::WireStatus::ok)
        response.set("X-Yukki-Numerical-Backend", numerical::backend_name(backend));
    response.keep_alive(false);
    response.body() = std::move(response_bytes);
    response.prepare_payload();
    err = guarded_io(io, stream, deadline, [&](Error& result) {
        http::async_write(stream, response, [&](Error ec, std::size_t) { result = ec; });
    });
    if (!err) {
        // Best effort TLS close_notify under the same original deadline.
        (void)guarded_io(io, stream, deadline, [&](Error& result) {
            stream.async_shutdown([&](Error ec) { result = ec; });
        });
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 8 && argc != 9) {
        std::cerr << "usage: numerical_spmv_httpd BIND PORT NODE SERVER_CERT SERVER_KEY CLIENT_CA CLIENT_SHA256 [cpu-fp64|cuda-fp64]\n";
        return 2;
    }
    try {
        auto backend = numerical::SpmvBackend::cpu;
        if (argc == 9) {
            const std::string profile = argv[8];
            if (profile == "cuda-fp64") backend = numerical::SpmvBackend::cuda_fp64;
            else if (profile != "cpu-fp64") throw std::invalid_argument("unsupported backend");
        }
        if (!numerical::qualify_backend(backend)) {
            std::cerr << "requested FP64 backend failed startup qualification\n";
            return 1;
        }
        unsigned port = 0;
        const std::string port_text = argv[2];
        const auto parsed = std::from_chars(port_text.data(), port_text.data() + port_text.size(), port);
        if (parsed.ec != std::errc{} || parsed.ptr != port_text.data() + port_text.size() ||
            port > 65535 || !valid_node(argv[3])) throw std::invalid_argument("invalid port or node");
        const auto fingerprint = normalize_fingerprint(argv[7]);
        // Numeric bind address only. The operator owns listener reachability.
        const auto address = asio::ip::make_address(argv[1]);
        asio::io_context io;
        ssl::context tls(ssl::context::tls_server);
        if (SSL_CTX_set_min_proto_version(tls.native_handle(), TLS1_3_VERSION) != 1 ||
            SSL_CTX_set_max_proto_version(tls.native_handle(), TLS1_3_VERSION) != 1)
            throw std::runtime_error("could not require TLS 1.3");
        SSL_CTX_set_options(tls.native_handle(), SSL_OP_NO_TICKET);
        SSL_CTX_set_session_cache_mode(tls.native_handle(), SSL_SESS_CACHE_OFF);
        if (SSL_CTX_set_max_early_data(tls.native_handle(), 0) != 1)
            throw std::runtime_error("could not disable TLS early data");
        tls.use_certificate_chain_file(argv[4]);
        tls.use_private_key_file(argv[5], ssl::context::pem);
        if (SSL_CTX_check_private_key(tls.native_handle()) != 1)
            throw std::runtime_error("server certificate/private key mismatch");
        tls.load_verify_file(argv[6]);
        tls.set_verify_mode(ssl::verify_peer | ssl::verify_fail_if_no_peer_cert);
        tls.set_verify_depth(4);
        tcp::acceptor acceptor(io);
        const tcp::endpoint endpoint(address, static_cast<unsigned short>(port));
        acceptor.open(endpoint.protocol());
        acceptor.bind(endpoint);
        acceptor.listen(8);
        std::cout << "LISTEN " << acceptor.local_endpoint().port() << std::endl;
        // One connection, one bounded request, fixed OS backlog. There is no
        // unbounded user-space queue, thread pool, or persistent session state.
        for (;;) {
            tcp::socket socket(io);
            Error ec;
            acceptor.accept(socket, ec);
            if (ec) throw std::runtime_error("accept failed");
            try {
                serve(io, std::move(socket), tls, argv[3], fingerprint, backend);
            } catch (const std::exception&) {
                // Do not expose peer contents or secret material in logs.
                std::cerr << "numerical request rejected\n";
            }
        }
    } catch (const std::exception&) {
        std::cerr << "numerical listener initialization or accept failed\n";
        return 1;
    }
}
