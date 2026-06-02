#include "mbedtls_websocket_client.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <mbedtls/error.h>
#include <mbedtls/sha1.h>
#include <mbedtls/version.h>
#include <random>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace konodoki::voice_dialog
{

namespace
{
constexpr char kWebSocketGuid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

std::string to_lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    return value;
}

std::string trim(std::string value)
{
    auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::string mbedtls_error(int code)
{
    std::array<char, 256> buffer{};
    mbedtls_strerror(code, buffer.data(), buffer.size());
    return buffer.data();
}

std::string base64_encode(uint8_t const *data, size_t size)
{
    static constexpr char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((size + 2) / 3) * 4);

    for (size_t i = 0; i < size; i += 3) {
        uint32_t value = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < size) {
            value |= static_cast<uint32_t>(data[i + 1]) << 8;
        }
        if (i + 2 < size) {
            value |= static_cast<uint32_t>(data[i + 2]);
        }

        out.push_back(table[(value >> 18) & 0x3f]);
        out.push_back(table[(value >> 12) & 0x3f]);
        out.push_back(i + 1 < size ? table[(value >> 6) & 0x3f] : '=');
        out.push_back(i + 2 < size ? table[value & 0x3f] : '=');
    }

    return out;
}

std::array<uint8_t, 16> random_key16()
{
    std::array<uint8_t, 16> key{};
    std::random_device rd;
    for (auto &byte : key) {
        byte = static_cast<uint8_t>(rd());
    }
    return key;
}

std::array<uint8_t, 4> random_mask()
{
    std::array<uint8_t, 4> mask{};
    std::random_device rd;
    for (auto &byte : mask) {
        byte = static_cast<uint8_t>(rd());
    }
    return mask;
}

MbedTlsWebSocketClient::UrlParts parse_url(std::string const &url)
{
    auto scheme_pos = url.find("://");
    if (scheme_pos == std::string::npos) {
        throw std::runtime_error("invalid websocket URL: " + url);
    }

    MbedTlsWebSocketClient::UrlParts parts;
    parts.scheme = url.substr(0, scheme_pos);
    if (parts.scheme != "ws" && parts.scheme != "wss") {
        throw std::runtime_error(
            "mbedTLS websocket client only supports ws/wss URLs");
    }

    auto authority_start = scheme_pos + 3;
    auto path_pos = url.find('/', authority_start);
    std::string authority =
        path_pos == std::string::npos ?
            url.substr(authority_start) :
            url.substr(authority_start, path_pos - authority_start);
    parts.target = path_pos == std::string::npos ? "/" : url.substr(path_pos);

    auto colon_pos = authority.rfind(':');
    if (colon_pos == std::string::npos) {
        parts.host = authority;
        parts.port = parts.scheme == "wss" ? "443" : "80";
    } else {
        parts.host = authority.substr(0, colon_pos);
        parts.port = authority.substr(colon_pos + 1);
    }
    if (parts.host.empty() || parts.port.empty()) {
        throw std::runtime_error("invalid websocket URL authority: " + url);
    }
    return parts;
}

bool is_forbidden_handshake_header(std::string const &name)
{
    auto lower = to_lower(name);
    return lower == "host" || lower == "connection" || lower == "upgrade" ||
           lower == "sec-websocket-key" ||
           lower == "sec-websocket-version";
}

bool response_has_accept(std::string const &response,
                         std::string const &expected)
{
    std::istringstream lines(response);
    std::string line;
    while (std::getline(lines, line)) {
        auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        auto name = to_lower(trim(line.substr(0, colon)));
        if (name == "sec-websocket-accept") {
            return trim(line.substr(colon + 1)) == expected;
        }
    }
    return false;
}

std::string host_header(MbedTlsWebSocketClient::UrlParts const &url)
{
    if ((url.scheme == "wss" && url.port == "443") ||
        (url.scheme == "ws" && url.port == "80")) {
        return url.host;
    }
    return url.host + ":" + url.port;
}

std::string websocket_accept(std::string const &key)
{
    std::string input = key + kWebSocketGuid;
    std::array<uint8_t, 20> digest{};
    mbedtls_sha1(reinterpret_cast<uint8_t const *>(input.data()),
                 input.size(), digest.data());
    return base64_encode(digest.data(), digest.size());
}
} // namespace

MbedTlsWebSocketClient::MbedTlsWebSocketClient(std::string tls_version)
    : tls_version_(std::move(tls_version))
{
    mbedtls_net_init(&net_);
    mbedtls_ssl_init(&ssl_);
    mbedtls_ssl_config_init(&ssl_config_);
    mbedtls_ctr_drbg_init(&ctr_drbg_);
    mbedtls_entropy_init(&entropy_);
}

MbedTlsWebSocketClient::~MbedTlsWebSocketClient()
{
    stop();
    mbedtls_ssl_free(&ssl_);
    mbedtls_ssl_config_free(&ssl_config_);
    mbedtls_ctr_drbg_free(&ctr_drbg_);
    mbedtls_entropy_free(&entropy_);
    mbedtls_net_free(&net_);
}

void MbedTlsWebSocketClient::set_text_handler(TextHandler handler)
{
    std::lock_guard<std::mutex> lock(callback_mtx_);
    text_handler_ = std::move(handler);
}

void MbedTlsWebSocketClient::set_binary_handler(BinaryHandler handler)
{
    std::lock_guard<std::mutex> lock(callback_mtx_);
    binary_handler_ = std::move(handler);
}

void MbedTlsWebSocketClient::set_close_handler(CloseHandler handler)
{
    std::lock_guard<std::mutex> lock(callback_mtx_);
    close_handler_ = std::move(handler);
}

void MbedTlsWebSocketClient::connect(std::string const &url,
                                     Headers const &headers)
{
    auto parts = parse_url(url);
    tls_handshake(parts);
    websocket_handshake(parts, headers);
    connected_.store(true);
    read_thread_ = std::thread([this]() { read_loop(); });
}

void MbedTlsWebSocketClient::stop()
{
    bool expected = false;
    if (!stopping_.compare_exchange_strong(expected, true)) {
        return;
    }

    connected_.store(false);
    if (tls_) {
        mbedtls_ssl_close_notify(&ssl_);
    }
    mbedtls_net_free(&net_);
    if (read_thread_.joinable()) {
        read_thread_.join();
    }
}

bool MbedTlsWebSocketClient::is_connected() const
{
    return connected_.load();
}

bool MbedTlsWebSocketClient::send_text(std::string const &message)
{
    return send_frame(0x1, reinterpret_cast<uint8_t const *>(message.data()),
                      message.size());
}

bool MbedTlsWebSocketClient::send_binary(std::vector<uint8_t> const &payload)
{
    return send_frame(0x2, payload.data(), payload.size());
}

void MbedTlsWebSocketClient::configure_tls_version()
{
    auto version = to_lower(trim(tls_version_));
    if (version.empty() || version == "default" || version == "latest") {
        return;
    }

    if (version == "1.2" || version == "tls1.2" || version == "tlsv1.2") {
#if defined(MBEDTLS_SSL_PROTO_TLS1_2)
        mbedtls_ssl_conf_min_tls_version(&ssl_config_,
                                         MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_max_tls_version(&ssl_config_,
                                         MBEDTLS_SSL_VERSION_TLS1_2);
        return;
#else
        throw std::runtime_error("mbedTLS build does not support TLS 1.2");
#endif
    }

    if (version == "1.3" || version == "tls1.3" || version == "tlsv1.3") {
#if defined(MBEDTLS_SSL_PROTO_TLS1_3)
        mbedtls_ssl_conf_min_tls_version(&ssl_config_,
                                         MBEDTLS_SSL_VERSION_TLS1_3);
        mbedtls_ssl_conf_max_tls_version(&ssl_config_,
                                         MBEDTLS_SSL_VERSION_TLS1_3);
        return;
#else
        throw std::runtime_error("mbedTLS build does not support TLS 1.3");
#endif
    }

    throw std::runtime_error("unsupported TLS version: " + tls_version_);
}

void MbedTlsWebSocketClient::tls_handshake(UrlParts const &url)
{
    tls_ = url.scheme == "wss";
    int ret = mbedtls_net_connect(&net_, url.host.c_str(), url.port.c_str(),
                                  MBEDTLS_NET_PROTO_TCP);
    if (ret != 0) {
        throw std::runtime_error("TCP connect failed: " + mbedtls_error(ret));
    }
    if (!tls_) {
        return;
    }

    static constexpr char pers[] = "bxi-voice-ws";
    ret = mbedtls_ctr_drbg_seed(&ctr_drbg_, mbedtls_entropy_func, &entropy_,
                                reinterpret_cast<uint8_t const *>(pers),
                                sizeof(pers) - 1);
    if (ret != 0) {
        throw std::runtime_error("mbedTLS RNG seed failed: " +
                                 mbedtls_error(ret));
    }

    ret = mbedtls_ssl_config_defaults(&ssl_config_, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        throw std::runtime_error("mbedTLS config defaults failed: " +
                                 mbedtls_error(ret));
    }

    configure_tls_version();
    mbedtls_ssl_conf_authmode(&ssl_config_, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&ssl_config_, mbedtls_ctr_drbg_random, &ctr_drbg_);

    ret = mbedtls_ssl_setup(&ssl_, &ssl_config_);
    if (ret != 0) {
        throw std::runtime_error("mbedTLS ssl setup failed: " +
                                 mbedtls_error(ret));
    }

    ret = mbedtls_ssl_set_hostname(&ssl_, url.host.c_str());
    if (ret != 0) {
        throw std::runtime_error("mbedTLS SNI setup failed: " +
                                 mbedtls_error(ret));
    }

    mbedtls_ssl_set_bio(&ssl_, &net_, mbedtls_net_send, mbedtls_net_recv,
                        nullptr);
    do {
        ret = mbedtls_ssl_handshake(&ssl_);
    } while (ret == MBEDTLS_ERR_SSL_WANT_READ ||
             ret == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (ret != 0) {
        throw std::runtime_error("mbedTLS handshake failed: " +
                                 mbedtls_error(ret));
    }
}

void MbedTlsWebSocketClient::websocket_handshake(UrlParts const &url,
                                                 Headers const &headers)
{
    auto key_bytes = random_key16();
    auto key = base64_encode(key_bytes.data(), key_bytes.size());

    std::ostringstream req;
    req << "GET " << url.target << " HTTP/1.1\r\n"
        << "Host: " << host_header(url) << "\r\n"
        << "Upgrade: websocket\r\n"
        << "Connection: Upgrade\r\n"
        << "Sec-WebSocket-Key: " << key << "\r\n"
        << "Sec-WebSocket-Version: 13\r\n";
    for (auto const &kv : headers) {
        if (!is_forbidden_handshake_header(kv.first)) {
            req << kv.first << ": " << kv.second << "\r\n";
        }
    }
    req << "\r\n";

    auto request = req.str();
    if (!write_all(reinterpret_cast<uint8_t const *>(request.data()),
                   request.size())) {
        throw std::runtime_error("failed to write WebSocket handshake");
    }

    std::string response;
    std::array<uint8_t, 512> buffer{};
    while (response.find("\r\n\r\n") == std::string::npos) {
        int ret = tls_ ? mbedtls_ssl_read(&ssl_, buffer.data(),
                                          buffer.size()) :
                         mbedtls_net_recv(&net_, buffer.data(),
                                          buffer.size());
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE)
            continue;
        if (ret <= 0) {
            throw std::runtime_error("failed to read WebSocket handshake: " +
                                     mbedtls_error(ret));
        }
        response.append(reinterpret_cast<char const *>(buffer.data()),
                        static_cast<size_t>(ret));
        if (response.size() > 64 * 1024) {
            throw std::runtime_error("WebSocket handshake response too large");
        }
    }

    auto first_line_end = response.find("\r\n");
    std::string status_line =
        first_line_end == std::string::npos ?
            response :
            response.substr(0, first_line_end);
    if (status_line.find(" 101 ") == std::string::npos) {
        throw std::runtime_error("WebSocket handshake failed: " +
                                 status_line);
    }
    if (!response_has_accept(response, websocket_accept(key))) {
        throw std::runtime_error("WebSocket handshake accept mismatch");
    }
}

void MbedTlsWebSocketClient::read_loop()
{
    std::vector<uint8_t> fragmented;
    uint8_t fragmented_opcode = 0;

    while (!stopping_.load()) {
        uint8_t header[2]{};
        if (!read_exact(header, sizeof(header))) {
            break;
        }

        bool fin = (header[0] & 0x80) != 0;
        uint8_t opcode = header[0] & 0x0f;
        bool masked = (header[1] & 0x80) != 0;
        uint64_t length = header[1] & 0x7f;
        if (length == 126) {
            uint8_t ext[2]{};
            if (!read_exact(ext, sizeof(ext))) {
                break;
            }
            length = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
        } else if (length == 127) {
            uint8_t ext[8]{};
            if (!read_exact(ext, sizeof(ext))) {
                break;
            }
            length = 0;
            for (uint8_t byte : ext) {
                length = (length << 8) | byte;
            }
        }

        uint8_t mask[4]{};
        if (masked && !read_exact(mask, sizeof(mask))) {
            break;
        }

        std::vector<uint8_t> payload(static_cast<size_t>(length));
        if (length > 0 && !read_exact(payload.data(), payload.size())) {
            break;
        }
        if (masked) {
            for (size_t i = 0; i < payload.size(); ++i) {
                payload[i] ^= mask[i % 4];
            }
        }

        if (opcode == 0x8) {
            break;
        }
        if (opcode == 0x9) {
            send_frame(0xA, payload.data(), payload.size());
            continue;
        }
        if (opcode == 0xA) {
            continue;
        }

        if (opcode == 0x0) {
            fragmented.insert(fragmented.end(), payload.begin(),
                              payload.end());
            if (!fin) {
                continue;
            }
            opcode = fragmented_opcode;
            payload.swap(fragmented);
            fragmented.clear();
            fragmented_opcode = 0;
        } else if (!fin) {
            fragmented = std::move(payload);
            fragmented_opcode = opcode;
            continue;
        }

        TextHandler text_handler;
        BinaryHandler binary_handler;
        {
            std::lock_guard<std::mutex> lock(callback_mtx_);
            text_handler = text_handler_;
            binary_handler = binary_handler_;
        }

        if (opcode == 0x1 && text_handler) {
            text_handler(std::string(payload.begin(), payload.end()));
        } else if (opcode == 0x2 && binary_handler) {
            binary_handler(std::move(payload));
        }
    }

    connected_.store(false);
    if (!stopping_.load()) {
        notify_close("closed");
    }
}

bool MbedTlsWebSocketClient::send_frame(uint8_t opcode, uint8_t const *data,
                                        size_t size)
{
    if (!connected_.load()) {
        return false;
    }

    std::vector<uint8_t> frame;
    frame.reserve(size + 14);
    frame.push_back(static_cast<uint8_t>(0x80 | opcode));
    if (size < 126) {
        frame.push_back(static_cast<uint8_t>(0x80 | size));
    } else if (size <= 0xffff) {
        frame.push_back(0x80 | 126);
        frame.push_back(static_cast<uint8_t>((size >> 8) & 0xff));
        frame.push_back(static_cast<uint8_t>(size & 0xff));
    } else {
        frame.push_back(0x80 | 127);
        uint64_t len = size;
        for (int i = 7; i >= 0; --i) {
            frame.push_back(static_cast<uint8_t>((len >> (i * 8)) & 0xff));
        }
    }

    auto mask = random_mask();
    frame.insert(frame.end(), mask.begin(), mask.end());
    for (size_t i = 0; i < size; ++i) {
        frame.push_back(data[i] ^ mask[i % 4]);
    }

    std::lock_guard<std::mutex> lock(write_mtx_);
    return write_all(frame.data(), frame.size());
}

bool MbedTlsWebSocketClient::read_exact(uint8_t *data, size_t size)
{
    size_t offset = 0;
    while (offset < size && !stopping_.load()) {
        int ret = tls_ ? mbedtls_ssl_read(&ssl_, data + offset,
                                          size - offset) :
                         mbedtls_net_recv(&net_, data + offset,
                                          size - offset);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        if (ret <= 0) {
            return false;
        }
        offset += static_cast<size_t>(ret);
    }
    return offset == size;
}

bool MbedTlsWebSocketClient::write_all(uint8_t const *data, size_t size)
{
    size_t offset = 0;
    while (offset < size && !stopping_.load()) {
        int ret = tls_ ? mbedtls_ssl_write(&ssl_, data + offset,
                                           size - offset) :
                         mbedtls_net_send(&net_, data + offset,
                                          size - offset);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        if (ret <= 0) {
            return false;
        }
        offset += static_cast<size_t>(ret);
    }
    return offset == size;
}

void MbedTlsWebSocketClient::notify_close(std::string reason)
{
    CloseHandler close_handler;
    {
        std::lock_guard<std::mutex> lock(callback_mtx_);
        close_handler = close_handler_;
    }
    if (close_handler) {
        close_handler(std::move(reason));
    }
}

} // namespace konodoki::voice_dialog
