#include "voice_dialog/backends/doubao/doubao_ws_transport.hpp"

#include <algorithm>
#include <array>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <ifaddrs.h>
#include <iomanip>
#include <iostream>
#include <memory>
#include <net/if.h>
#include <netpacket/packet.h>
#include <ng-log/logging.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/ssl.h>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <unistd.h>

namespace konodoki
{

namespace
{
std::string json_string(boost::json::value const &value, char const *key,
                        std::string fallback = {})
{
    if (!value.is_object())
        return fallback;
    auto const &obj = value.as_object();
    auto *found = obj.if_contains(key);
    if (!found || !found->is_string())
        return fallback;
    return std::string(found->as_string().c_str());
}

std::string infer_scheme(std::string scheme, std::string const &port)
{
    if (!scheme.empty())
        return scheme;
    return port == "443" ? "wss" : "ws";
}

std::string trim_ascii(std::string value)
{
    value.erase(value.begin(),
                std::find_if(value.begin(), value.end(), [](unsigned char ch) {
                    return !std::isspace(ch);
                }));
    value.erase(std::find_if(value.rbegin(), value.rend(),
                             [](unsigned char ch) { return !std::isspace(ch); })
                    .base(),
                value.end());
    return value;
}

std::string lowercase_ascii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                   });
    return value;
}

std::string base64_encode(unsigned char const *data, size_t size)
{
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((size + 2) / 3) * 4);

    for (size_t i = 0; i < size; i += 3) {
        uint32_t value = data[i] << 16;
        if (i + 1 < size)
            value |= data[i + 1] << 8;
        if (i + 2 < size)
            value |= data[i + 2];

        out.push_back(kTable[(value >> 18) & 0x3f]);
        out.push_back(kTable[(value >> 12) & 0x3f]);
        out.push_back(i + 1 < size ? kTable[(value >> 6) & 0x3f] : '=');
        out.push_back(i + 2 < size ? kTable[value & 0x3f] : '=');
    }

    return out;
}

std::string base64_encode(std::string const &value)
{
    return base64_encode(reinterpret_cast<unsigned char const *>(value.data()),
                         value.size());
}

std::string openssl_error_string()
{
    auto const err = ERR_get_error();
    if (err == 0) {
        return "unknown OpenSSL error";
    }

    std::array<char, 256> buffer{};
    ERR_error_string_n(err, buffer.data(), buffer.size());
    return buffer.data();
}

std::string read_text_file(std::string const &path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return {};
    }

    std::ostringstream content;
    content << ifs.rdbuf();
    return content.str();
}

std::string current_hostname()
{
    std::array<char, 256> buffer{};
    if (gethostname(buffer.data(), buffer.size() - 1) != 0) {
        return {};
    }
    return trim_ascii(buffer.data());
}

std::string current_machine_id()
{
    auto value = read_text_file("/var/lib/dbus/machine-id");
    value.erase(std::remove(value.begin(), value.end(), '\0'), value.end());
    return trim_ascii(value);
}

bool starts_with(std::string const &value, char const *prefix)
{
    return value.rfind(prefix, 0) == 0;
}

int interface_rank(std::string const &name)
{
    if (starts_with(name, "eth") || starts_with(name, "enp") ||
        starts_with(name, "ens") || starts_with(name, "eno") ||
        starts_with(name, "wlan") || starts_with(name, "wlp")) {
        return 0;
    }
    if (starts_with(name, "docker") || starts_with(name, "br-") ||
        starts_with(name, "veth") || starts_with(name, "tun") ||
        starts_with(name, "tap") || starts_with(name, "virbr")) {
        return 20;
    }
    return 10;
}

std::string format_mac_address(unsigned char const *addr, size_t size)
{
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (size_t i = 0; i < size; ++i) {
        if (i != 0) {
            oss << ':';
        }
        oss << std::setw(2) << static_cast<int>(addr[i]);
    }
    return oss.str();
}

std::string current_mac_address()
{
    struct ifaddrs *raw_ifaddrs = nullptr;
    if (getifaddrs(&raw_ifaddrs) != 0 || raw_ifaddrs == nullptr) {
        return {};
    }
    std::unique_ptr<struct ifaddrs, decltype(&freeifaddrs)> guard(raw_ifaddrs,
                                                                  freeifaddrs);

    struct Candidate {
        std::string name;
        std::string mac;
    };
    std::vector<Candidate> candidates;

    for (auto *ifa = raw_ifaddrs; ifa != nullptr; ifa = ifa->ifa_next) {
        if (ifa->ifa_addr == nullptr || ifa->ifa_addr->sa_family != AF_PACKET ||
            (ifa->ifa_flags & IFF_LOOPBACK) != 0 ||
            (ifa->ifa_flags & IFF_UP) == 0) {
            continue;
        }

        auto *addr = reinterpret_cast<sockaddr_ll *>(ifa->ifa_addr);
        if (addr->sll_halen != 6) {
            continue;
        }

        auto const *mac =
            reinterpret_cast<unsigned char const *>(addr->sll_addr);
        bool all_zero = true;
        for (size_t i = 0; i < 6; ++i) {
            all_zero &= mac[i] == 0;
        }
        if (all_zero) {
            continue;
        }

        candidates.push_back(
            Candidate{ ifa->ifa_name, format_mac_address(mac, 6) });
    }

    if (candidates.empty()) {
        return {};
    }

    std::sort(candidates.begin(), candidates.end(),
              [](Candidate const &lhs, Candidate const &rhs) {
                  auto const lhs_rank = interface_rank(lhs.name);
                  auto const rhs_rank = interface_rank(rhs.name);
                  if (lhs_rank != rhs_rank) {
                      return lhs_rank < rhs_rank;
                  }
                  return lhs.name < rhs.name;
              });
    return candidates.front().mac;
}

std::string machine_identity()
{
    auto hostname = current_hostname();
    auto machine_id = current_machine_id();
    auto mac_address = current_mac_address();

    if (hostname.empty()) {
        LOG(WARNING)
            << "无法读取 hostname，Doubao auth identity 使用 unknown-host";
        hostname = "unknown-host";
    }
    if (machine_id.empty()) {
        LOG(WARNING)
            << "无法读取 machine_id，Doubao auth identity 使用 unknown-machine";
        machine_id = "unknown-machine";
    }
    if (mac_address.empty()) {
        LOG(WARNING)
            << "无法读取 MAC 地址，Doubao auth identity 使用 unknown-mac";
        mac_address = "unknown-mac";
    }

    return hostname + ":" + machine_id + ":" + mac_address;
}

std::string join_path(std::string const &dir, std::string const &filename)
{
    if (dir.empty() || dir == ".") {
        return filename;
    }
    if (dir.back() == '/') {
        return dir + filename;
    }
    return dir + "/" + filename;
}

std::string public_key_path(boost::json::value const &config)
{
    if (auto path = json_string(config, "public_key_path"); !path.empty()) {
        return path;
    }
    if (auto config_dir = json_string(config, "_config_dir");
        !config_dir.empty()) {
        return join_path(config_dir, "public.pem");
    }
    return "config/public.pem";
}

std::string rsa_public_encrypt_base64(std::string const &public_key_file,
                                      std::string const &plaintext)
{
    std::unique_ptr<BIO, decltype(&BIO_free)> bio(
        BIO_new_file(public_key_file.c_str(), "r"), BIO_free);
    if (!bio) {
        throw std::runtime_error(
            "failed to open public key file: " + public_key_file + ": " +
            openssl_error_string());
    }

    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr),
        EVP_PKEY_free);
    if (!pkey) {
        throw std::runtime_error(
            "failed to parse public key file: " + public_key_file + ": " +
            openssl_error_string());
    }

    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(
        EVP_PKEY_CTX_new(pkey.get(), nullptr), EVP_PKEY_CTX_free);
    if (!ctx || EVP_PKEY_encrypt_init(ctx.get()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_padding(ctx.get(), RSA_PKCS1_OAEP_PADDING) <= 0 ||
        EVP_PKEY_CTX_set_rsa_oaep_md(ctx.get(), EVP_sha256()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_mgf1_md(ctx.get(), EVP_sha256()) <= 0) {
        throw std::runtime_error("failed to initialize RSA public encrypt: " +
                                 openssl_error_string());
    }

    size_t encrypted_size = 0;
    auto const *input =
        reinterpret_cast<unsigned char const *>(plaintext.data());
    if (EVP_PKEY_encrypt(ctx.get(), nullptr, &encrypted_size, input,
                         plaintext.size()) <= 0) {
        throw std::runtime_error("failed to measure RSA public encrypt: " +
                                 openssl_error_string());
    }

    std::vector<unsigned char> encrypted(encrypted_size);
    if (EVP_PKEY_encrypt(ctx.get(), encrypted.data(), &encrypted_size, input,
                         plaintext.size()) <= 0) {
        throw std::runtime_error("failed to RSA public encrypt: " +
                                 openssl_error_string());
    }

    encrypted.resize(encrypted_size);
    return base64_encode(encrypted.data(), encrypted.size());
}

void generate_doubao_auth_headers(boost::json::value &header,
                                  boost::json::value const &config)
{
    if (!header.is_object()) {
        return;
    }

    auto &headers = header.as_object();
    auto *access_key = headers.if_contains("X-Api-Access-Key");
    auto *robot_key = headers.if_contains("X-Api-Robot-Key");
    auto *connect_id = headers.if_contains("X-Api-Connect-Id");
    auto const needs_access_key = access_key && access_key->is_string() &&
                                  access_key->as_string().empty();
    auto const needs_robot_key = robot_key && robot_key->is_string() &&
                                 robot_key->as_string().empty();
    auto const needs_connect_id = connect_id && connect_id->is_string() &&
                                  connect_id->as_string().empty();
    if (!needs_access_key && !needs_robot_key && !needs_connect_id) {
        return;
    }

    std::string identity;
    if (needs_access_key || needs_robot_key) {
        identity = machine_identity();
        // printf("%s\n",identity.c_str());
    }
    if (needs_access_key) {
        headers["X-Api-Access-Key"] = base64_encode(identity);
        // printf("%s\n",headers["X-Api-Access-Key"].as_string().c_str());
    }
    if (needs_robot_key) {
        headers["X-Api-Robot-Key"] =
            rsa_public_encrypt_base64(public_key_path(config), identity);
        // printf("%s\n",headers["X-Api-Robot-Key"].as_string().c_str());
    }
    if (needs_connect_id) {
        headers["X-Api-Connect-Id"] =
            boost::uuids::to_string(boost::uuids::random_generator()());
        // printf("%s\n",headers["X-Api-Connect-Id"].as_string().c_str());
    }
}

struct HeaderDecorator {
    boost::json::value const &header;
    std::string &logid;

    void operator()(websocket::request_type &req) const
    {
        printf("发送连接请求\r\n");

        if (header.is_object()) {
            for (auto const &kv : header.as_object()) {
                if (!kv.value().is_string()) {
                    continue;
                }
                auto const name = kv.key();
                auto const &value = kv.value().as_string();
                req.set(beast::string_view(name.data(), name.size()),
                        beast::string_view(value.data(), value.size()));
            }
        }

        req.set(boost::beast::http::field::user_agent, "BoostBeastClient");
    }

    void operator()(websocket::response_type &res) const
    {
        printf("收到连接响应\r\n");
        auto it = res.find("X-Tt-Logid");
        if (it != res.end()) {
            logid = std::string(it->value());
        }
    }
};
} // namespace

DoubaoWsTransport::DoubaoWsTransport(boost::json::value &config_jv)
    : config_jv_(config_jv)
    , work_guard_(net::make_work_guard(ioc_))
    , ctx_(ssl::context::tlsv12_client)
{
    try {
        load_connect_config();
        reconnecting_.store(true);
        connected_.store(connect_websocket());
        reconnecting_.store(false);
    } catch (std::exception const &e) {
        LOG(ERROR) << "握手失败，错误信息: " << e.what() << std::endl;
        connected_.store(false);
        reconnecting_.store(false);
    }
    if (connected_.load()) {
        read_loop();
    }
}

void DoubaoWsTransport::load_connect_config()
{
    ws_connect_config_ = config_jv_.at("ws_connect_config");
    base_header_ = ws_connect_config_.at("headers");

    host_ = json_string(ws_connect_config_, "host");
    port_ = json_string(ws_connect_config_, "port");
    target_ = json_string(ws_connect_config_, "target", "/");
    scheme_ = json_string(ws_connect_config_, "scheme");
    if (scheme_.empty()) {
        scheme_ = json_string(ws_connect_config_, "protocol");
    }
    scheme_ = infer_scheme(scheme_, port_);
    if (host_.empty() || port_.empty()) {
        throw std::runtime_error(
            "doubao ws_connect_config.host/port is required");
    }
    if (target_.empty()) {
        target_ = "/";
    }
}

bool DoubaoWsTransport::connect_websocket()
{
    std::lock_guard<std::mutex> lock(write_mtx_);
    try {
        close_streams();
        buffer_.consume(buffer_.size());
        if (ioc_.stopped()) {
            ioc_.restart();
        }

        boost::json::value header = base_header_;
        generate_doubao_auth_headers(header, config_jv_);

        tcp::resolver resolver{ ioc_ };
        auto const results = resolver.resolve(host_, port_);

        std::string logid;
        if (scheme_ == "ws") {
            plain_ws_ =
                std::make_unique<websocket::stream<beast::tcp_stream>>(ioc_);
            beast::get_lowest_layer(*plain_ws_).connect(results);
            plain_ws_->set_option(websocket::stream_base::decorator(
                HeaderDecorator{ header, logid }));
            plain_ws_->handshake(host_, target_);
        } else if (scheme_ == "wss") {
            ssl_ws_ = std::make_unique<
                websocket::stream<beast::ssl_stream<beast::tcp_stream>>>(ioc_,
                                                                         ctx_);
            beast::get_lowest_layer(*ssl_ws_).connect(results);
            if (!SSL_set_tlsext_host_name(ssl_ws_->next_layer().native_handle(),
                                          host_.c_str())) {
                throw boost::system::system_error(
                    static_cast<int>(::ERR_get_error()),
                    boost::asio::error::get_ssl_category());
            }
            ssl_ws_->next_layer().handshake(ssl::stream_base::client);
            ssl_ws_->set_option(websocket::stream_base::decorator(
                HeaderDecorator{ header, logid }));
            ssl_ws_->handshake(host_, target_);
        } else {
            throw std::runtime_error("unsupported doubao websocket scheme: " +
                                     scheme_);
        }

        LOG(INFO) << "成功连接至" << (scheme_ == "wss" ? "wss" : "ws")
                  << "服务器，LogID: " << logid << std::endl;
        return true;
    } catch (std::exception const &e) {
        LOG(ERROR) << "握手失败，错误信息: " << e.what() << std::endl;
        close_streams();
        return false;
    }
}

void DoubaoWsTransport::close_streams()
{
    beast::error_code ec;
    if (plain_ws_) {
        try {
            beast::get_lowest_layer(*plain_ws_).cancel();
        } catch (const std::exception &) {
        }
        plain_ws_->next_layer().socket().shutdown(tcp::socket::shutdown_both,
                                                  ec);
        ec.clear();
        plain_ws_->next_layer().socket().close(ec);
        plain_ws_.reset();
    }
    if (ssl_ws_) {
        try {
            beast::get_lowest_layer(*ssl_ws_).cancel();
        } catch (const std::exception &) {
        }
        ssl_ws_->next_layer().next_layer().socket().shutdown(
            tcp::socket::shutdown_both, ec);
        ec.clear();
        ssl_ws_->next_layer().next_layer().socket().close(ec);
        ssl_ws_.reset();
    }
}

void DoubaoWsTransport::mark_disconnected(beast::error_code const &ec)
{
    if (!connected_.exchange(false)) {
        return;
    }

    std::cerr << "连接断开: " << ec.message() << std::endl;
    LOG(WARNING) << "WebSocket 连接断开: " << ec.message();
    std::lock_guard<std::mutex> lock(write_mtx_);
    close_streams();
}

void DoubaoWsTransport::set_packet_handler(
    std::function<void(DoubaoBinaryPacket)> on_packet_on_strand)
{
    packet_handler_ = std::move(on_packet_on_strand);
}

void DoubaoWsTransport::run()
{
    try {
        ioc_.run();
    } catch (const std::exception &e) {
        LOG(ERROR) << "IO 上下文运行异常: " << e.what();
    }
}

void DoubaoWsTransport::stop()
{
    bool expected = false;
    if (!stopped_.compare_exchange_strong(expected, true)) {
        return;
    }

    connected_.store(false);
    reconnecting_.store(false);
    work_guard_.reset();
    {
        std::lock_guard<std::mutex> lock(write_mtx_);
        if (plain_ws_) {
            try {
                beast::get_lowest_layer(*plain_ws_).cancel();
            } catch (const std::exception &) {
            }
        } else if (ssl_ws_) {
            try {
                beast::get_lowest_layer(*ssl_ws_).cancel();
            } catch (const std::exception &) {
            }
        }
        close_streams();
    }

    ioc_.stop();
    thread_pool_.stop();
    thread_pool_.join();
}

void DoubaoWsTransport::write_sync(const std::vector<uint8_t> &bytes)
{
    if (stopped_.load() || reconnecting_.load() || !connected_.load()) {
        return;
    }

    beast::error_code ec;
    {
        std::lock_guard<std::mutex> lock(write_mtx_);
        if (plain_ws_) {
            plain_ws_->write(boost::asio::buffer(bytes), ec);
        } else if (ssl_ws_) {
            ssl_ws_->write(boost::asio::buffer(bytes), ec);
        } else {
            return;
        }
    }
    if (ec && !stopped_.load()) {
        LOG(ERROR) << "WebSocket 同步发送失败: " << ec.message();
        mark_disconnected(ec);
    }
}

void DoubaoWsTransport::write_async(std::vector<uint8_t> bytes)
{
    if (stopped_.load() || reconnecting_.load() || !connected_.load()) {
        return;
    }

    boost::asio::post(ioc_, [this, bytes = std::move(bytes)]() mutable {
        if (stopped_.load() || reconnecting_.load() || !connected_.load()) {
            return;
        }

        beast::error_code ec;
        {
            std::lock_guard<std::mutex> lock(write_mtx_);
            if (plain_ws_) {
                plain_ws_->write(boost::asio::buffer(bytes), ec);
            } else if (ssl_ws_) {
                ssl_ws_->write(boost::asio::buffer(bytes), ec);
            } else {
                return;
            }
        }
        if (ec && !stopped_.load()) {
            LOG(ERROR) << "异步发送失败: " << ec.message();
            mark_disconnected(ec);
        }
    });
}

bool DoubaoWsTransport::reconnect_if_disconnected()
{
    if (stopped_.load() || connected_.load()) {
        return false;
    }

    std::unique_lock<std::mutex> lock(reconnect_mtx_, std::try_to_lock);
    if (!lock.owns_lock() || connected_.load()) {
        return false;
    }

    reconnecting_.store(true);
    bool ok = connect_websocket();
    connected_.store(ok);
    reconnecting_.store(false);
    if (ok) {
        read_loop();
    }
    return ok;
}

void DoubaoWsTransport::read_loop()
{
    if (stopped_.load() || !connected_.load()) {
        return;
    }
    if (plain_ws_) {
        read_loop_plain();
    } else if (ssl_ws_) {
        read_loop_ssl();
    }
}

void DoubaoWsTransport::read_loop_plain()
{
    plain_ws_->async_read(buffer_, [this](beast::error_code ec,
                                          std::size_t /*bytes_transferred*/) {
        if (stopped_.load()) {
            return;
        }
        if (ec) {
            mark_disconnected(ec);
            return;
        }
        DoubaoBinaryPacket p = parse_doubao_packet(buffer_);
        read_loop();
        net::post(strand_, [this, p = std::move(p)]() mutable {
            if (packet_handler_) {
                packet_handler_(std::move(p));
            }
        });
    });
}

void DoubaoWsTransport::read_loop_ssl()
{
    ssl_ws_->async_read(buffer_, [this](beast::error_code ec,
                                        std::size_t /*bytes_transferred*/) {
        if (stopped_.load()) {
            return;
        }
        if (ec) {
            mark_disconnected(ec);
            return;
        }
        DoubaoBinaryPacket p = parse_doubao_packet(buffer_);
        read_loop();
        net::post(strand_, [this, p = std::move(p)]() mutable {
            if (packet_handler_) {
                packet_handler_(std::move(p));
            }
        });
    });
}

} // namespace konodoki
