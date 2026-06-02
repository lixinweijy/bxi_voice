#include "mbedtls_http_client.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/version.h>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace konodoki::voice_dialog
{

namespace
{
struct UrlParts {
    std::string scheme;
    std::string host;
    std::string port;
    std::string target;
};

struct Connection {
    mbedtls_net_context net{};
    mbedtls_ssl_context ssl{};
    mbedtls_ssl_config ssl_config{};
    mbedtls_ctr_drbg_context ctr_drbg{};
    mbedtls_entropy_context entropy{};
    bool tls{ false };
    bool ssl_ready{ false };

    Connection()
    {
        mbedtls_net_init(&net);
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&ssl_config);
        mbedtls_ctr_drbg_init(&ctr_drbg);
        mbedtls_entropy_init(&entropy);
    }

    ~Connection()
    {
        if (ssl_ready) {
            mbedtls_ssl_close_notify(&ssl);
        }
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&ssl_config);
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
        mbedtls_net_free(&net);
    }
};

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

UrlParts parse_url(std::string const &url)
{
    auto scheme_pos = url.find("://");
    if (scheme_pos == std::string::npos) {
        throw std::runtime_error("invalid HTTP URL: " + url);
    }

    UrlParts parts;
    parts.scheme = url.substr(0, scheme_pos);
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
        parts.port = parts.scheme == "https" ? "443" : "80";
    } else {
        parts.host = authority.substr(0, colon_pos);
        parts.port = authority.substr(colon_pos + 1);
    }

    if ((parts.scheme != "http" && parts.scheme != "https") ||
        parts.host.empty() || parts.port.empty()) {
        throw std::runtime_error("invalid HTTP URL: " + url);
    }
    return parts;
}

bool has_header(MbedTlsHttpClient::Headers const &headers,
                std::string const &name)
{
    auto expected = to_lower(name);
    for (auto const &kv : headers) {
        if (to_lower(kv.first) == expected) {
            return true;
        }
    }
    return false;
}

std::string host_header(UrlParts const &url)
{
    if ((url.scheme == "https" && url.port == "443") ||
        (url.scheme == "http" && url.port == "80")) {
        return url.host;
    }
    return url.host + ":" + url.port;
}

void configure_tls_version(mbedtls_ssl_config &ssl_config,
                           std::string tls_version)
{
    auto version = to_lower(trim(std::move(tls_version)));
    if (version.empty() || version == "default" || version == "latest") {
        return;
    }

    if (version == "1.2" || version == "tls1.2" || version == "tlsv1.2") {
#if defined(MBEDTLS_SSL_PROTO_TLS1_2)
        mbedtls_ssl_conf_min_tls_version(&ssl_config,
                                         MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_max_tls_version(&ssl_config,
                                         MBEDTLS_SSL_VERSION_TLS1_2);
        return;
#else
        throw std::runtime_error("mbedTLS build does not support TLS 1.2");
#endif
    }

    if (version == "1.3" || version == "tls1.3" || version == "tlsv1.3") {
#if defined(MBEDTLS_SSL_PROTO_TLS1_3)
        mbedtls_ssl_conf_min_tls_version(&ssl_config,
                                         MBEDTLS_SSL_VERSION_TLS1_3);
        mbedtls_ssl_conf_max_tls_version(&ssl_config,
                                         MBEDTLS_SSL_VERSION_TLS1_3);
        return;
#else
        throw std::runtime_error("mbedTLS build does not support TLS 1.3");
#endif
    }

    throw std::runtime_error("unsupported TLS version: " + tls_version);
}

void connect_socket(Connection &conn, UrlParts const &url,
                    std::string const &tls_version)
{
    conn.tls = url.scheme == "https";
    int ret = mbedtls_net_connect(&conn.net, url.host.c_str(),
                                  url.port.c_str(), MBEDTLS_NET_PROTO_TCP);
    if (ret != 0) {
        throw std::runtime_error("TCP connect failed: " + mbedtls_error(ret));
    }

    if (!conn.tls) {
        return;
    }

    static constexpr char pers[] = "bxi-voice-http";
    ret = mbedtls_ctr_drbg_seed(&conn.ctr_drbg, mbedtls_entropy_func,
                                &conn.entropy,
                                reinterpret_cast<unsigned char const *>(pers),
                                sizeof(pers) - 1);
    if (ret != 0) {
        throw std::runtime_error("mbedTLS RNG seed failed: " +
                                 mbedtls_error(ret));
    }

    ret = mbedtls_ssl_config_defaults(&conn.ssl_config, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        throw std::runtime_error("mbedTLS config defaults failed: " +
                                 mbedtls_error(ret));
    }

    configure_tls_version(conn.ssl_config, tls_version);
    mbedtls_ssl_conf_authmode(&conn.ssl_config, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&conn.ssl_config, mbedtls_ctr_drbg_random,
                         &conn.ctr_drbg);
    mbedtls_ssl_conf_read_timeout(&conn.ssl_config, 60000);

    ret = mbedtls_ssl_setup(&conn.ssl, &conn.ssl_config);
    if (ret != 0) {
        throw std::runtime_error("mbedTLS ssl setup failed: " +
                                 mbedtls_error(ret));
    }

    ret = mbedtls_ssl_set_hostname(&conn.ssl, url.host.c_str());
    if (ret != 0) {
        throw std::runtime_error("mbedTLS SNI setup failed: " +
                                 mbedtls_error(ret));
    }

    mbedtls_ssl_set_bio(&conn.ssl, &conn.net, mbedtls_net_send,
                        nullptr, mbedtls_net_recv_timeout);
    do {
        ret = mbedtls_ssl_handshake(&conn.ssl);
    } while (ret == MBEDTLS_ERR_SSL_WANT_READ ||
             ret == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (ret != 0) {
        throw std::runtime_error("mbedTLS handshake failed: " +
                                 mbedtls_error(ret));
    }
    conn.ssl_ready = true;
}

bool write_all(Connection &conn, unsigned char const *data, size_t size)
{
    size_t offset = 0;
    while (offset < size) {
        int ret = conn.tls ?
            mbedtls_ssl_write(&conn.ssl, data + offset, size - offset) :
            mbedtls_net_send(&conn.net, data + offset, size - offset);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        if (ret <= 0) {
            return false;
        }
        offset += static_cast<size_t>(ret);
    }
    return true;
}

int read_some(Connection &conn, unsigned char *data, size_t size)
{
    while (true) {
        int ret = conn.tls ?
            mbedtls_ssl_read(&conn.ssl, data, size) :
            mbedtls_net_recv(&conn.net, data, size);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ ||
            ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            return 0;
        }
        if (ret == MBEDTLS_ERR_SSL_TIMEOUT) {
            throw std::runtime_error("HTTP response read timeout");
        }
        return ret;
    }
}

std::string make_request(UrlParts const &url,
                         MbedTlsHttpClient::Headers headers,
                         std::string const &body)
{
    if (!has_header(headers, "Host")) {
        headers["Host"] = host_header(url);
    }
    if (!has_header(headers, "Content-Length")) {
        headers["Content-Length"] = std::to_string(body.size());
    }
    if (!has_header(headers, "Connection")) {
        headers["Connection"] = "close";
    }

    std::ostringstream req;
    req << "POST " << url.target << " HTTP/1.1\r\n";
    for (auto const &kv : headers) {
        req << kv.first << ": " << kv.second << "\r\n";
    }
    req << "\r\n" << body;
    return req.str();
}

bool decode_chunked(std::string const &body, std::string &decoded)
{
    std::string out;
    size_t pos = 0;
    while (true) {
        auto line_end = body.find("\r\n", pos);
        if (line_end == std::string::npos) {
            return false;
        }
        auto line = trim(body.substr(pos, line_end - pos));
        auto extension = line.find(';');
        if (extension != std::string::npos) {
            line = line.substr(0, extension);
        }

        size_t chunk_size = 0;
        try {
            chunk_size = std::stoull(line, nullptr, 16);
        } catch (std::exception const &) {
            throw std::runtime_error("invalid HTTP chunk size");
        }

        pos = line_end + 2;
        if (body.size() < pos + chunk_size + 2) {
            return false;
        }
        out.append(body.data() + pos, chunk_size);
        pos += chunk_size;
        if (body.compare(pos, 2, "\r\n") != 0) {
            throw std::runtime_error("invalid HTTP chunk terminator");
        }
        pos += 2;
        if (chunk_size == 0) {
            decoded = std::move(out);
            return true;
        }
    }
}

size_t content_length(MbedTlsHttpClient::Headers const &headers)
{
    auto found = headers.find("content-length");
    if (found == headers.end()) {
        return static_cast<size_t>(-1);
    }
    try {
        return std::stoull(trim(found->second));
    } catch (std::exception const &) {
        throw std::runtime_error("invalid HTTP Content-Length");
    }
}

bool is_chunked(MbedTlsHttpClient::Headers const &headers)
{
    auto found = headers.find("transfer-encoding");
    return found != headers.end() &&
           to_lower(found->second).find("chunked") != std::string::npos;
}

MbedTlsHttpClient::Response parse_response_head(std::string const &head)
{
    std::istringstream stream(head);
    std::string status_line;
    if (!std::getline(stream, status_line)) {
        throw std::runtime_error("empty HTTP response");
    }
    status_line = trim(status_line);

    auto first_space = status_line.find(' ');
    auto second_space = first_space == std::string::npos ?
        std::string::npos :
        status_line.find(' ', first_space + 1);
    if (first_space == std::string::npos) {
        throw std::runtime_error("invalid HTTP status line: " + status_line);
    }

    MbedTlsHttpClient::Response response;
    response.status_code =
        std::stoi(status_line.substr(first_space + 1,
                                     second_space - first_space - 1));
    if (second_space != std::string::npos) {
        response.reason = trim(status_line.substr(second_space + 1));
    }

    std::string line;
    while (std::getline(stream, line)) {
        auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        response.headers[to_lower(trim(line.substr(0, colon)))] =
            trim(line.substr(colon + 1));
    }
    return response;
}

MbedTlsHttpClient::Response read_response(Connection &conn)
{
    std::string raw;
    std::array<unsigned char, 4096> buffer{};
    while (raw.find("\r\n\r\n") == std::string::npos) {
        int ret = read_some(conn, buffer.data(), buffer.size());
        if (ret <= 0) {
            throw std::runtime_error("failed to read HTTP response headers");
        }
        raw.append(reinterpret_cast<char const *>(buffer.data()),
                   static_cast<size_t>(ret));
        if (raw.size() > 64 * 1024) {
            throw std::runtime_error("HTTP response headers too large");
        }
    }

    auto head_end = raw.find("\r\n\r\n");
    auto response = parse_response_head(raw.substr(0, head_end));
    std::string body = raw.substr(head_end + 4);

    if (is_chunked(response.headers)) {
        std::string decoded;
        while (!decode_chunked(body, decoded)) {
            int ret = read_some(conn, buffer.data(), buffer.size());
            if (ret <= 0) {
                throw std::runtime_error("truncated HTTP chunked response");
            }
            body.append(reinterpret_cast<char const *>(buffer.data()),
                        static_cast<size_t>(ret));
        }
        response.body = std::move(decoded);
        return response;
    }

    auto length = content_length(response.headers);
    if (length != static_cast<size_t>(-1)) {
        while (body.size() < length) {
            int ret = read_some(conn, buffer.data(), buffer.size());
            if (ret <= 0) {
                throw std::runtime_error("truncated HTTP response body");
            }
            body.append(reinterpret_cast<char const *>(buffer.data()),
                        static_cast<size_t>(ret));
        }
        body.resize(length);
        response.body = std::move(body);
        return response;
    }

    while (true) {
        int ret = read_some(conn, buffer.data(), buffer.size());
        if (ret <= 0) {
            break;
        }
        body.append(reinterpret_cast<char const *>(buffer.data()),
                    static_cast<size_t>(ret));
    }
    response.body = std::move(body);
    return response;
}
} // namespace

MbedTlsHttpClient::MbedTlsHttpClient(std::string tls_version)
    : tls_version_(std::move(tls_version))
{
}

MbedTlsHttpClient::Response
MbedTlsHttpClient::post(std::string const &url, Headers headers,
                        std::string const &body) const
{
    auto parts = parse_url(url);
    Connection conn;
    connect_socket(conn, parts, tls_version_);

    auto request = make_request(parts, std::move(headers), body);
    if (!write_all(conn,
                   reinterpret_cast<unsigned char const *>(request.data()),
                   request.size())) {
        throw std::runtime_error("failed to write HTTP request");
    }

    return read_response(conn);
}

} // namespace konodoki::voice_dialog
