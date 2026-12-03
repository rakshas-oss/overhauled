// SPDX-License-Identifier: MIT
#include "wasm_handoff_http_server.h"
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/json.hpp>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <chrono>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#endif

namespace nvlink::broker::wasm_handoff {
namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace json = boost::json;
namespace ssl = asio::ssl;
using tcp = asio::ip::tcp;
using TlsStream = ssl::stream<tcp::socket>;
constexpr char kContract[] = "wasm-handoff/1";
constexpr std::size_t kPrepareLimit = 1024U * 1024U;
constexpr std::size_t kChunkLimit = 6U * 1024U * 1024U;
constexpr std::size_t kActivationLimit = 16U * 1024U;
constexpr std::size_t kHeaderLimit = 16U * 1024U;
constexpr std::size_t kMaximumModules = 256;
constexpr std::size_t kMaximumArtifactBytes = 256U * 1024U * 1024U;
// Conservative reservation for one TLS session, bounded request body and headers.
// Covers the bounded HTTP body, parsed JSON tree, decoded chunk and TLS/session state.
constexpr std::size_t kConnectionMemoryCharge = 32U * 1024U * 1024U;

[[noreturn]] void invalid(const std::string& message) { throw std::runtime_error(message); }

const json::value& required(const json::object& object, const char* key) {
    auto it = object.find(key);
    if (it == object.end()) invalid(std::string("missing field: ") + key);
    return it->value();
}
const json::object& object_value(const json::value& value, const char* name) {
    if (!value.is_object()) invalid(std::string(name) + " must be an object");
    return value.as_object();
}
const json::array& array_value(const json::value& value, const char* name) {
    if (!value.is_array()) invalid(std::string(name) + " must be an array");
    return value.as_array();
}
std::string string_value(const json::value& value, const char* name,
                         std::size_t maximum, bool allow_empty = false) {
    if (!value.is_string()) invalid(std::string(name) + " must be a string");
    const auto& text = value.as_string();
    if (text.size() > maximum || (!allow_empty && text.empty()))
        invalid(std::string(name) + " is empty or exceeds its size limit");
    return std::string(text.data(), text.size());
}
std::string string_field(const json::object& object, const char* key,
                         std::size_t maximum, bool allow_empty = false) {
    return string_value(required(object, key), key, maximum, allow_empty);
}
std::uint64_t unsigned_value(const json::value& value, const char* name) {
    if (value.is_uint64()) return value.as_uint64();
    if (value.is_int64() && value.as_int64() >= 0)
        return static_cast<std::uint64_t>(value.as_int64());
    invalid(std::string(name) + " must be a non-negative integer");
}
std::uint64_t unsigned_field(const json::object& object, const char* key) {
    return unsigned_value(required(object, key), key);
}
bool bool_field(const json::object& object, const char* key) {
    const auto& value = required(object, key);
    if (!value.is_bool()) invalid(std::string(key) + " must be a boolean");
    return value.as_bool();
}
void check_keys(const json::object& object,
                std::initializer_list<const char*> required_keys,
                std::initializer_list<const char*> optional_keys = {}) {
    std::set<std::string> allowed;
    for (const char* key : required_keys) {
        allowed.emplace(key);
        if (object.find(key) == object.end()) invalid(std::string("missing field: ") + key);
    }
    for (const char* key : optional_keys) allowed.emplace(key);
    for (const auto& item : object) {
        const std::string key(item.key().data(), item.key().size());
        if (!allowed.count(key)) invalid(std::string("unexpected field: ") + key);
    }
}
std::vector<std::uint8_t> base64_decode(const std::string& encoded, std::size_t maximum) {
    if (encoded.empty() || encoded.size() > ((maximum + 2U) / 3U) * 4U ||
        encoded.size() % 4U) invalid("base64 field is empty or exceeds its encoded size limit");
    for (unsigned char c : encoded) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '+' || c == '/' || c == '='))
            invalid("base64 field contains an invalid character");
    }
    const auto padding = encoded.size() - encoded.find_last_not_of('=' ) - 1U;
    if (padding > 2U || (padding && encoded.find('=') < encoded.size() - padding))
        invalid("base64 padding is malformed");
    std::vector<std::uint8_t> output((encoded.size() / 4U) * 3U);
    const int decoded = EVP_DecodeBlock(output.data(),
        reinterpret_cast<const unsigned char*>(encoded.data()),
        static_cast<int>(encoded.size()));
    if (decoded < 0) invalid("base64 decoding failed");
    std::size_t length = static_cast<std::size_t>(decoded) - padding;
    if (length > maximum) invalid("decoded base64 field exceeds its size limit");
    output.resize(length);
    return output;
}
std::string base64_encode(const std::uint8_t* data, std::size_t size) {
    if (size > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        invalid("signature is too large");
    std::string output(4U * ((size + 2U) / 3U), '\0');
    const int written = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(&output[0]),
                                         data, static_cast<int>(size));
    if (written < 0) invalid("base64 encoding failed");
    output.resize(static_cast<std::size_t>(written));
    return output;
}
Ed25519Signature signature_field(const json::object& object, const char* key,
                                 const std::string& expected_key_id) {
    const auto& signature = object_value(required(object, key), key);
    check_keys(signature, {"alg", "key_id", "value"});
    if (string_field(signature, "alg", 16) != "Ed25519" ||
        string_field(signature, "key_id", 128) != expected_key_id)
        invalid("signature algorithm or key identity is inconsistent");
    const auto decoded = base64_decode(string_field(signature, "value", 128), 64);
    if (decoded.size() != 64) invalid("Ed25519 signature must contain 64 bytes");
    Ed25519Signature result{};
    std::copy(decoded.begin(), decoded.end(), result.begin());
    return result;
}
SignedMetadata parse_metadata(const json::object& root) {
    check_keys(root, {"contract", "message_id", "issued_at", "expires_at", "audience",
                      "sender", "nonce", "payload", "signature"});
    if (string_field(root, "contract", 64) != kContract) invalid("unsupported handoff contract");
    const auto& sender = object_value(required(root, "sender"), "sender");
    check_keys(sender, {"issuer", "subject", "key_id"});
    SignedMetadata metadata;
    metadata.message_id = string_field(root, "message_id", 64);
    metadata.issued_at = unsigned_field(root, "issued_at");
    metadata.expires_at = unsigned_field(root, "expires_at");
    metadata.audience = string_field(root, "audience", 256);
    metadata.issuer = string_field(sender, "issuer", 256);
    metadata.subject = string_field(sender, "subject", 256);
    metadata.key_id = string_field(sender, "key_id", 128);
    metadata.nonce = string_field(root, "nonce", 128);
    metadata.signature = signature_field(root, "signature", metadata.key_id);
    return metadata;
}
PrepareRequest parse_prepare(const json::object& root) {
    PrepareRequest request;
    request.envelope = parse_metadata(root);
    const auto& payload = object_value(required(root, "payload"), "payload");
    check_keys(payload, {"kind", "request_id", "deployment_id", "release_id",
        "artifact_set_digest", "manifest_digest", "modules", "runtime_policy", "limits",
        "required_capabilities", "publisher_provenance"}, {"preferred_backend"});
    if (string_field(payload, "kind", 64) != "prepare_request")
        invalid("wrong payload kind for prepare endpoint");
    request.request_id = string_field(payload, "request_id", 64);
    request.deployment_id = string_field(payload, "deployment_id", 128);
    request.release_id = string_field(payload, "release_id", 128);
    request.artifact_set_digest = string_field(payload, "artifact_set_digest", 71);
    request.manifest_digest = string_field(payload, "manifest_digest", 71);
    request.runtime_policy = string_field(payload, "runtime_policy", 32);
    auto preferred = payload.find("preferred_backend");
    if (preferred != payload.end())
        request.preferred_backend = string_value(preferred->value(), "preferred_backend", 128, true);

    const auto& limits = object_value(required(payload, "limits"), "limits");
    check_keys(limits, {"fuel", "max_instances", "memory_bytes", "wall_time_ms"});
    request.requested_fuel = unsigned_field(limits, "fuel");
    request.requested_memory_bytes = unsigned_field(limits, "memory_bytes");
    request.requested_wall_time_ms = unsigned_field(limits, "wall_time_ms");
    const auto instances = unsigned_field(limits, "max_instances");
    if (instances > std::numeric_limits<std::uint32_t>::max()) invalid("max_instances overflow");
    request.requested_max_instances = static_cast<std::uint32_t>(instances);

    const auto& modules = array_value(required(payload, "modules"), "modules");
    if (modules.empty() || modules.size() > kMaximumModules) invalid("module count exceeds limit");
    request.modules.reserve(modules.size());
    for (const auto& item : modules) {
        const auto& module = object_value(item, "module");
        check_keys(module, {"module_id", "version", "digest", "size_bytes", "format"});
        ModuleDescriptor descriptor;
        descriptor.module_id = string_field(module, "module_id", 128);
        descriptor.version = string_field(module, "version", 64);
        descriptor.digest = string_field(module, "digest", 71);
        descriptor.size_bytes = unsigned_field(module, "size_bytes");
        descriptor.format = string_field(module, "format", 32);
        if (descriptor.size_bytes > 64U * 1024U * 1024U ||
            descriptor.size_bytes > std::numeric_limits<std::size_t>::max())
            invalid("module size exceeds transport bounds");
        request.modules.push_back(std::move(descriptor));
    }
    const auto& capabilities =
        array_value(required(payload, "required_capabilities"), "required_capabilities");
    if (capabilities.size() > 256) invalid("too many required capabilities");
    for (const auto& item : capabilities)
        request.required_capabilities.push_back(string_value(item, "capability", 128));

    const auto& publisher = object_value(required(payload, "publisher_provenance"), "publisher_provenance");
    check_keys(publisher, {"issuer", "subject", "key_id", "audience", "issued_at",
                           "expires_at", "signature"});
    request.publisher.issuer = string_field(publisher, "issuer", 256);
    request.publisher.subject = string_field(publisher, "subject", 256);
    request.publisher.key_id = string_field(publisher, "key_id", 128);
    request.publisher.audience = string_field(publisher, "audience", 128);
    request.publisher.issued_at = unsigned_field(publisher, "issued_at");
    request.publisher.expires_at = unsigned_field(publisher, "expires_at");
    request.publisher.signature = signature_field(publisher, "signature", request.publisher.key_id);
    return request;
}
ArtifactChunkMessage parse_chunk(const json::object& root) {
    ArtifactChunkMessage chunk;
    chunk.envelope = parse_metadata(root);
    const auto& payload = object_value(required(root, "payload"), "payload");
    check_keys(payload, {"kind", "transfer_id", "artifact_digest", "offset",
                         "total_length", "chunk_digest", "data", "final"});
    if (string_field(payload, "kind", 64) != "artifact_chunk")
        invalid("wrong payload kind for chunk endpoint");
    chunk.transfer_id = string_field(payload, "transfer_id", 64);
    chunk.artifact_digest = string_field(payload, "artifact_digest", 71);
    chunk.offset = unsigned_field(payload, "offset");
    chunk.total_length = unsigned_field(payload, "total_length");
    chunk.chunk_digest = string_field(payload, "chunk_digest", 71);
    chunk.final = bool_field(payload, "final");
    const auto encoded = string_field(payload, "data", kChunkLimit);
    chunk.data = base64_decode(encoded, 4U * 1024U * 1024U);
    if (!chunk.total_length || chunk.total_length > kMaximumArtifactBytes ||
        chunk.offset > chunk.total_length || chunk.data.size() > chunk.total_length - chunk.offset)
        invalid("chunk offset or total length exceeds artifact bounds");
    return chunk;
}
ActivationRequest parse_activation(const json::object& root) {
    ActivationRequest activation;
    activation.envelope = parse_metadata(root);
    const auto& payload = object_value(required(root, "payload"), "payload");
    check_keys(payload, {"kind", "request_id", "transfer_id"});
    if (string_field(payload, "kind", 64) != "activate_request")
        invalid("wrong payload kind for activation endpoint");
    activation.request_id = string_field(payload, "request_id", 64);
    activation.transfer_id = string_field(payload, "transfer_id", 64);
    return activation;
}
std::string serialize_decision(const PrepareDecision& d) {
    json::object out;
    out["accepted"] = d.accepted; out["request_id"] = d.request_id; out["decision"] = d.decision;
    if (d.accepted) {
        out["artifact_transfer_id"] = d.transfer_id; out["chunk_size_bytes"] = d.chunk_size_bytes;
        out["backend_id"] = d.backend_id; out["engine"] = d.engine;
        out["engine_version"] = d.engine_version; out["abi_profile"] = d.abi_profile;
        json::array caps; for (const auto& cap : d.accepted_capabilities) caps.emplace_back(cap);
        out["accepted_capabilities"] = std::move(caps);
    } else out["rejection_code"] = d.rejection_code;
    out["message_id"] = d.envelope.message_id; out["issued_at"] = d.envelope.issued_at;
    out["expires_at"] = d.envelope.expires_at; out["nonce"] = d.envelope.nonce;
    out["audience"] = d.envelope.audience; out["issuer"] = d.envelope.issuer;
    out["subject"] = d.envelope.subject; out["signer_key_id"] = d.envelope.key_id;
    out["signature"] = base64_encode(d.envelope.signature.data(), d.envelope.signature.size());
    return json::serialize(out);
}
std::string serialize_receipt(const HandoffReceipt& r) {
    json::object out;
    out["request_id"] = r.request_id; out["deployment_id"] = r.deployment_id;
    out["release_id"] = r.release_id; out["state"] = r.state; out["backend_id"] = r.backend_id;
    out["engine"] = r.engine; out["engine_version"] = r.engine_version;
    out["abi_profile"] = r.abi_profile; out["artifact_set_digest"] = r.artifact_set_digest;
    out["issued_at"] = r.issued_at; out["expires_at"] = r.expires_at;
    out["message_id"] = r.message_id; out["nonce"] = r.nonce; out["audience"] = r.audience;
    out["issuer"] = r.issuer; out["subject"] = r.subject; out["signer_key_id"] = r.signer_key_id;
    out["signature"] = base64_encode(r.signature.data(), r.signature.size());
    return json::serialize(out);
}
std::string normalize_fingerprint(const std::string& input) {
    std::string result; result.reserve(input.size());
    for (char ch : input) {
        if (ch == ':') continue;
        const unsigned char c = static_cast<unsigned char>(ch);
        if (!std::isxdigit(c)) invalid("client certificate fingerprint must be SHA-256 hex");
        result.push_back(static_cast<char>(std::tolower(c)));
    }
    if (result.size() != 64) invalid("client certificate fingerprint must contain 64 hex digits");
    return result;
}
bool valid_domain(const std::string& s) {
    return !s.empty() && s.size() <= 128 && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
               (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}
std::string peer_fingerprint(SSL* handle) {
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    X509* certificate = SSL_get1_peer_certificate(handle);
#else
    X509* certificate = SSL_get_peer_certificate(handle);
#endif
    if (!certificate) invalid("TLS peer did not provide a client certificate");
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int length = 0;
    const int ok = X509_digest(certificate, EVP_sha256(), digest.data(), &length);
    X509_free(certificate);
    if (ok != 1 || length != 32) invalid("could not fingerprint TLS client certificate");
    static constexpr char hex[] = "0123456789abcdef";
    std::string result; result.reserve(64);
    for (unsigned int i = 0; i < length; ++i) {
        result.push_back(hex[digest[i] >> 4]); result.push_back(hex[digest[i] & 0x0f]);
    }
    return result;
}
void set_socket_timeouts(tcp::socket& socket, std::uint32_t seconds) {
    const auto native = socket.native_handle();
#ifdef _WIN32
    const DWORD ms = static_cast<DWORD>(seconds * 1000U);
    if (::setsockopt(native, SOL_SOCKET, SO_RCVTIMEO,
            reinterpret_cast<const char*>(&ms), sizeof(ms)) != 0 ||
        ::setsockopt(native, SOL_SOCKET, SO_SNDTIMEO,
            reinterpret_cast<const char*>(&ms), sizeof(ms)) != 0)
        invalid("could not configure TLS socket timeouts");
#else
    const timeval timeout{static_cast<time_t>(seconds), 0};
    if (::setsockopt(native, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
        ::setsockopt(native, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0)
        invalid("could not configure TLS socket timeouts");
#endif
}
http::response<http::string_body> response_for(unsigned version, http::status status,
                                                std::string body, bool keep_alive) {
    http::response<http::string_body> response{status, version};
    response.set(http::field::server, "Overhauled-WASM-Handoff");
    if (!body.empty()) response.set(http::field::content_type, "application/json");
    response.keep_alive(keep_alive); response.body() = std::move(body); response.prepare_payload();
    return response;
}
void write_error(TlsStream& stream, unsigned version, http::status status, const char* message) {
    boost::system::error_code ec;
    auto response = response_for(version, status,
        std::string("{\"error\":\"") + message + "\"}", false);
    http::write(stream, response, ec);
}
std::size_t route_limit(const std::string& target) {
    if (target == "/v1/wasm-handoff/prepare") return kPrepareLimit;
    if (target == "/v1/wasm-handoff/chunks") return kChunkLimit;
    if (target == "/v1/wasm-handoff/activate") return kActivationLimit;
    return 0;
}
void validate_domain_sender(const SignedMetadata& metadata,
                            const HandoffClientDomainBinding& binding) {
    if (metadata.issuer != binding.sender_issuer ||
        metadata.subject != binding.sender_subject ||
        metadata.key_id != binding.sender_key_id)
        invalid("signed Ed25519 sender identity does not match the authenticated TLS domain");
}
} // namespace

class HandoffHttpServer::Impl {
public:
    Impl(HandoffReceiver& handoff_receiver, const HandoffHttpServerConfig& config)
        : receiver(handoff_receiver), cfg(config), tls(ssl::context::tls_server),
          acceptor(io), executor(config.connection_workers, config.maximum_queued_connections,
                                 1024U * 1024U * 1024U) {
        if (cfg.bind_address.empty() || cfg.server_certificate_chain_file.empty() ||
            cfg.server_private_key_file.empty() || cfg.client_ca_file.empty() ||
            cfg.connection_workers == 0 || cfg.connection_workers > 64 ||
            cfg.maximum_queued_connections == 0 || cfg.maximum_queued_connections > 128 ||
            cfg.socket_timeout_seconds == 0 || cfg.socket_timeout_seconds > 300 ||
            cfg.maximum_requests_per_connection == 0 ||
            cfg.maximum_requests_per_connection > 4096 || cfg.client_domains.empty())
            invalid("mTLS handoff server configuration is incomplete or outside bounds");
        for (const auto& item : cfg.client_domains) {
            const auto fingerprint = normalize_fingerprint(item.certificate_sha256);
            if (!valid_domain(item.user_domain) ||
                item.sender_issuer.empty() || item.sender_issuer.size() > 256 ||
                item.sender_subject.empty() || item.sender_subject.size() > 256 ||
                item.sender_key_id.empty() || item.sender_key_id.size() > 128)
                invalid("configured domain or Ed25519 sender identity is invalid");
            if (!domains.emplace(fingerprint, item).second)
                invalid("duplicate client certificate fingerprint binding");
        }
        tls.set_options(ssl::context::default_workarounds |
                        ssl::context::no_sslv2 | ssl::context::no_sslv3);
        if (SSL_CTX_set_min_proto_version(tls.native_handle(), TLS1_3_VERSION) != 1)
            invalid("could not require TLS 1.3");
        tls.use_certificate_chain_file(cfg.server_certificate_chain_file);
        tls.use_private_key_file(cfg.server_private_key_file, ssl::context::pem);
        if (SSL_CTX_check_private_key(tls.native_handle()) != 1)
            invalid("server certificate and private key do not match");
        tls.load_verify_file(cfg.client_ca_file);
        tls.set_verify_mode(ssl::verify_peer | ssl::verify_fail_if_no_peer_cert);
        tls.set_verify_depth(4);
        const auto address = asio::ip::make_address(cfg.bind_address);
        acceptor.open(address.is_v6() ? tcp::v6() : tcp::v4());
        acceptor.set_option(asio::socket_base::reuse_address(true));
        if (address.is_v6()) acceptor.set_option(asio::ip::v6_only(true));
        acceptor.bind(tcp::endpoint(address, cfg.port));
        acceptor.listen(asio::socket_base::max_listen_connections);
        bound_port = acceptor.local_endpoint().port();
    }
    void run() {
        bool expected = false;
        if (!running.compare_exchange_strong(expected, true)) invalid("accept loop already running");
        // A synchronous accept can remain blocked when another thread closes
        // the listening descriptor on some platforms. Non-blocking accept keeps
        // stop() deterministic without tying up a worker or broker thread.
        boost::system::error_code mode_ec;
        acceptor.non_blocking(true, mode_ec);
        if (mode_ec) {
            running.store(false);
            throw std::runtime_error("could not enable non-blocking handoff acceptor");
        }
        while (!stopping.load()) {
            tcp::socket socket(io);
            boost::system::error_code ec;
            acceptor.accept(socket, ec);
            if (ec) {
                if (stopping.load() || ec == asio::error::operation_aborted ||
                    ec == asio::error::bad_descriptor) break;
                if (ec == asio::error::would_block || ec == asio::error::try_again) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                if (ec == asio::error::interrupted || ec == asio::error::connection_aborted)
                    continue;
                break;
            }
            auto shared = std::make_shared<tcp::socket>(std::move(socket));
            if (!executor.try_submit(kConnectionMemoryCharge,
                    [this, shared] { serve_connection(*shared); })) {
                boost::system::error_code ignored;
                shared->shutdown(tcp::socket::shutdown_both, ignored); shared->close(ignored);
            }
        }
        running.store(false);
    }
    void stop() noexcept {
        stopping.store(true);
        boost::system::error_code ignored;
        acceptor.cancel(ignored); acceptor.close(ignored);
    }
    void serve_connection(tcp::socket& socket) noexcept {
        try {
            set_socket_timeouts(socket, cfg.socket_timeout_seconds);
            TlsStream stream(std::move(socket), tls);
            boost::system::error_code ec;
            stream.handshake(ssl::stream_base::server, ec);
            if (ec || SSL_get_verify_result(stream.native_handle()) != X509_V_OK) return;
            const auto fingerprint = peer_fingerprint(stream.native_handle());
            const auto binding = domains.find(fingerprint);
            if (binding == domains.end()) return;
            beast::flat_buffer buffer;
            for (std::size_t n = 0; n < cfg.maximum_requests_per_connection && !stopping.load(); ++n) {
                http::request_parser<http::string_body> parser;
                parser.header_limit(kHeaderLimit);
                parser.body_limit(kChunkLimit);
                http::read_header(stream, buffer, parser, ec);
                if (ec == http::error::end_of_stream || ec == beast::error::timeout ||
                    ec == asio::error::operation_aborted) break;
                if (ec) { write_error(stream, 11, http::status::bad_request, "malformed HTTP request"); break; }
                const auto& request = parser.get();
                const unsigned version = request.version();
                if (version != 11) {
                    write_error(stream, version, http::status::http_version_not_supported, "HTTP/1.1 is required"); break;
                }
                if (request.method() != http::verb::post) {
                    write_error(stream, version, http::status::method_not_allowed, "POST is required"); break;
                }
                const std::string target(request.target().data(), request.target().size());
                const auto limit = route_limit(target);
                if (!limit) { write_error(stream, version, http::status::not_found, "unknown handoff endpoint"); break; }
                const auto content_type = request[http::field::content_type];
                if (std::string(content_type.data(), content_type.size()) != "application/json") {
                    write_error(stream, version, http::status::unsupported_media_type, "application/json is required"); break;
                }
                const auto domain = request["X-Yukki-Domain"];
                if (std::string(domain.data(), domain.size()) != binding->second.user_domain) {
                    write_error(stream, version, http::status::forbidden,
                                "TLS certificate is not authorized for this domain"); break;
                }
                const auto contract = request["X-Yukki-Handoff-Contract"];
                if (std::string(contract.data(), contract.size()) != kContract) {
                    write_error(stream, version, http::status::bad_request, "handoff contract header mismatch"); break;
                }
                const auto encoding = request[http::field::content_encoding];
                if (!encoding.empty() && encoding != "identity") {
                    write_error(stream, version, http::status::unsupported_media_type, "content encoding is unsupported"); break;
                }
                if (request.find(http::field::expect) != request.end()) {
                    write_error(stream, version, http::status::expectation_failed, "Expect headers are unsupported"); break;
                }
                // The sender uses Content-Length. Requiring it lets us enforce
                // the route-specific body bound before Beast allocates the body;
                // rejecting chunked transfer prevents bypassing that check.
                if (request.find(http::field::transfer_encoding) != request.end()) {
                    write_error(stream, version, http::status::bad_request, "chunked transfer encoding is unsupported"); break;
                }
                const auto length_header = request[http::field::content_length];
                if (length_header.empty()) {
                    write_error(stream, version, http::status::length_required, "Content-Length is required"); break;
                }
                std::uint64_t declared_length = 0;
                const auto* length_begin = length_header.data();
                const auto* length_end = length_begin + length_header.size();
                const auto parsed_length = std::from_chars(length_begin, length_end, declared_length);
                if (parsed_length.ec != std::errc{} || parsed_length.ptr != length_end ||
                    declared_length == 0) {
                    write_error(stream, version, http::status::bad_request, "invalid Content-Length"); break;
                }
                if (declared_length > limit) {
                    write_error(stream, version, http::status::payload_too_large, "request body exceeds endpoint limit"); break;
                }
                http::read(stream, buffer, parser, ec);
                if (ec == http::error::body_limit) {
                    write_error(stream, version, http::status::payload_too_large, "request body exceeds endpoint limit"); break;
                }
                if (ec) { write_error(stream, version, http::status::bad_request, "request body is malformed or incomplete"); break; }
                const auto& complete = parser.get();
                const bool keep_alive = complete.keep_alive() && n + 1U < cfg.maximum_requests_per_connection;
                std::string body;
                http::status status = http::status::ok;
                try {
                    const auto parsed = json::parse(complete.body());
                    const auto& root = object_value(parsed, "signed envelope");
                    if (target == "/v1/wasm-handoff/prepare") {
                        const auto request_message = parse_prepare(root);
                        validate_domain_sender(request_message.envelope, binding->second);
                        body = serialize_decision(receiver.prepare(request_message));
                    } else if (target == "/v1/wasm-handoff/chunks") {
                        const auto chunk = parse_chunk(root);
                        validate_domain_sender(chunk.envelope, binding->second);
                        std::string detail;
                        if (!receiver.append_chunk(chunk, &detail)) {
                            status = http::status::unprocessable_entity;
                            body = "{\"error\":\"chunk rejected\"}";
                        }
                    } else {
                        const auto activation = parse_activation(root);
                        validate_domain_sender(activation.envelope, binding->second);
                        HandoffReceipt receipt;
                        std::string detail;
                        if (!receiver.activate(activation, &receipt, &detail)) {
                            status = http::status::conflict;
                            body = "{\"error\":\"activation rejected\"}";
                        } else body = serialize_receipt(receipt);
                    }
                } catch (const std::exception&) {
                    status = http::status::bad_request;
                    body = "{\"error\":\"invalid handoff request\"}";
                } catch (...) {
                    status = http::status::internal_server_error;
                    body = "{\"error\":\"handoff processing failed\"}";
                }
                if (target == "/v1/wasm-handoff/chunks" && status == http::status::ok) {
                    http::response<http::empty_body> response{http::status::no_content, version};
                    response.set(http::field::server, "Overhauled-WASM-Handoff");
                    response.keep_alive(keep_alive);
                    http::write(stream, response, ec);
                } else {
                    auto response = response_for(version, status, std::move(body), keep_alive);
                    http::write(stream, response, ec);
                }
                if (ec || !keep_alive) break;
            }
            stream.shutdown(ec);
        } catch (...) {
            // One malformed peer or failed TLS session cannot terminate the worker pool.
        }
    }
    HandoffReceiver& receiver;
    HandoffHttpServerConfig cfg;
    asio::io_context io;
    ssl::context tls;
    tcp::acceptor acceptor;
    WasmHandoffExecutor executor;
    std::map<std::string, HandoffClientDomainBinding> domains;
    std::atomic<bool> stopping{false}, running{false};
    std::uint16_t bound_port = 0;
};
HandoffHttpServer::HandoffHttpServer(HandoffReceiver& receiver, const HandoffHttpServerConfig& config)
    : pimpl_(std::make_unique<Impl>(receiver, config)) {}
HandoffHttpServer::~HandoffHttpServer() { stop(); }
void HandoffHttpServer::run() { pimpl_->run(); }
void HandoffHttpServer::stop() noexcept { if (pimpl_) pimpl_->stop(); }
std::uint16_t HandoffHttpServer::local_port() const noexcept { return pimpl_ ? pimpl_->bound_port : 0; }
WasmHandoffExecutor::Snapshot HandoffHttpServer::snapshot() const noexcept {
    return pimpl_ ? pimpl_->executor.snapshot() : WasmHandoffExecutor::Snapshot{0,0,0,0,0};
}
} // namespace nvlink::broker::wasm_handoff
