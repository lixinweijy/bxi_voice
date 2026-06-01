#include "voice_dialog/backends/xiaozhi/xiaozhi_realtime_transport.hpp"

#include <arpa/inet.h>
#include <boost/beast/http.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <iomanip>
#include <ifaddrs.h>
#include <iostream>
#include <net/if.h>
#include <netpacket/packet.h>
#include <ng-log/logging.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace konodoki
{

namespace http = beast::http;

namespace
{
struct UrlParts {
    std::string scheme;
    std::string host;
    std::string port;
    std::string target;
};

struct NetworkIdentity {
    std::string ip;
    std::string mac;
};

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

boost::json::value const &xiaozhi_config(boost::json::value const &config)
{
    if (!config.is_object())
        return config;
    auto const &obj = config.as_object();
    auto *nested = obj.if_contains("xiaozhi");
    return nested && nested->is_object() ? *nested : config;
}

UrlParts parse_url(std::string const &url, std::string default_port)
{
    auto scheme_end = url.find("://");
    if (scheme_end == std::string::npos)
        throw std::runtime_error("invalid url: " + url);

    UrlParts parts;
    parts.scheme = url.substr(0, scheme_end);
    auto authority_begin = scheme_end + 3;
    auto target_begin = url.find('/', authority_begin);
    std::string authority =
        target_begin == std::string::npos
            ? url.substr(authority_begin)
            : url.substr(authority_begin, target_begin - authority_begin);
    parts.target =
        target_begin == std::string::npos ? "/" : url.substr(target_begin);

    auto colon = authority.rfind(':');
    if (colon != std::string::npos) {
        parts.host = authority.substr(0, colon);
        parts.port = authority.substr(colon + 1);
    } else {
        parts.host = authority;
        parts.port = std::move(default_port);
    }

    if (parts.host.empty())
        throw std::runtime_error("invalid url host: " + url);
    if (parts.target.empty())
        parts.target = "/";
    return parts;
}

std::string form_url_encode(std::string const &value)
{
    std::ostringstream oss;
    oss << std::uppercase << std::hex;
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            oss << static_cast<char>(c);
        } else if (c == ' ') {
            oss << '+';
        } else {
            oss << '%' << std::setw(2) << std::setfill('0')
                << static_cast<int>(c) << std::setfill(' ');
        }
    }
    return oss.str();
}

std::string append_query(std::string target, std::string const &query)
{
    target += target.find('?') == std::string::npos ? '?' : '&';
    target += query;
    return target;
}

std::string format_mac(uint8_t const *addr)
{
    std::ostringstream oss;
    oss << std::uppercase << std::hex << std::setfill('0');
    for (int i = 0; i < 6; ++i) {
        if (i > 0)
            oss << ':';
        oss << std::setw(2) << static_cast<int>(addr[i]);
    }
    return oss.str();
}

NetworkIdentity detect_network_identity()
{
    ifaddrs *ifaddr = nullptr;
    if (getifaddrs(&ifaddr) == -1)
        return {};

    std::string iface;
    NetworkIdentity identity;

    for (auto *ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr)
            continue;
        if ((ifa->ifa_flags & IFF_LOOPBACK) || !(ifa->ifa_flags & IFF_UP))
            continue;
        if (ifa->ifa_addr->sa_family != AF_INET)
            continue;

        char ip[INET_ADDRSTRLEN] = {};
        auto *addr = reinterpret_cast<sockaddr_in *>(ifa->ifa_addr);
        if (!inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip)))
            continue;

        iface = ifa->ifa_name;
        identity.ip = ip;
        break;
    }

    if (!iface.empty()) {
        for (auto *ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || iface != ifa->ifa_name)
                continue;
            if (ifa->ifa_addr->sa_family != AF_PACKET)
                continue;
            auto *addr = reinterpret_cast<sockaddr_ll *>(ifa->ifa_addr);
            if (addr->sll_halen == 6) {
                identity.mac = format_mac(addr->sll_addr);
                break;
            }
        }
    }

    freeifaddrs(ifaddr);
    return identity;
}

std::string current_compile_time()
{
    auto now = std::chrono::system_clock::now();
    std::time_t now_time = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    localtime_r(&now_time, &tm);
    std::ostringstream oss;
    oss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

boost::json::object make_ota_payload(std::string const &ip,
                                     std::string const &mac,
                                     std::string const &client_id)
{
    boost::json::object application;
    application["name"] = client_id;
    application["version"] = "1.0.0";
    application["compile_time"] = current_compile_time();
    application["idf_version"] = "4.4.3";
    application["elf_sha256"] =
        "1234567890abcdef1234567890abcdef1234567890abcdef";

    boost::json::object ota;
    ota["label"] = client_id;

    boost::json::object board;
    board["type"] = client_id;
    board["ssid"] = client_id;
    board["rssi"] = 0;
    board["channel"] = 0;
    board["ip"] = ip;
    board["mac"] = mac;

    boost::json::object chip_info;
    chip_info["model"] = 0;
    chip_info["cores"] = 0;
    chip_info["revision"] = 0;
    chip_info["features"] = 0;

    boost::json::object partition;
    partition["label"] = "";
    partition["type"] = 0;
    partition["subtype"] = 0;
    partition["address"] = 0;
    partition["size"] = 0;

    boost::json::array partition_table;
    partition_table.emplace_back(std::move(partition));

    boost::json::object payload;
    payload["version"] = 0;
    payload["uuid"] = client_id;
    payload["application"] = std::move(application);
    payload["ota"] = std::move(ota);
    payload["board"] = std::move(board);
    payload["flash_size"] = 0;
    payload["minimum_free_heap_size"] = 0;
    payload["mac_address"] = mac;
    payload["chip_model_name"] = "bxi";
    payload["chip_info"] = std::move(chip_info);
    payload["partition_table"] = std::move(partition_table);
    return payload;
}

boost::json::value post_ota_request(UrlParts const &ota_url,
                                    std::string const &device_id,
                                    std::string const &client_id,
                                    std::string const &ip)
{
    // 修改 scheme 检查，现在支持 http 和 https
    if (ota_url.scheme != "http" && ota_url.scheme != "https") {
        throw std::runtime_error(
            "xiaozhi ota_host currently supports http:// or https:// URLs");
    }

    net::io_context ioc;
    tcp::resolver resolver{ ioc };
    
    bool is_https = (ota_url.scheme == "https");
    
    // 构建请求体
    auto body = boost::json::serialize(
        make_ota_payload(ip, device_id, client_id));

    http::request<http::string_body> req{ http::verb::post, ota_url.target, 11 };
    req.set(http::field::host, ota_url.host);
    req.set(http::field::accept, "*/*");
    req.set(http::field::accept_language, "zh-CN,zh;q=0.9");
    req.set(http::field::connection, "keep-alive");
    req.set(http::field::content_type, "application/json");
    req.set(http::field::user_agent,
            "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 "
            "(KHTML, like Gecko) Chrome/147.0.0.0 Safari/537.36");
    req.set("Device-Id", device_id);
    req.set("Client-Id", client_id);
    req.body() = std::move(body);
    req.prepare_payload();

    LOG(INFO) << "[小智] 发送 OTA 请求: " << ota_url.scheme << "://" 
              << ota_url.host << ota_url.target;

    if (is_https) {
        // HTTPS 实现
        ssl::context ctx(ssl::context::tlsv12_client);
        
        // 配置 SSL，生产环境建议验证证书
        // ctx.set_verify_mode(ssl::verify_none);  // 跳过证书验证（测试用）
        ctx.set_verify_mode(ssl::verify_peer);  // 生产环境用这个
        ctx.set_default_verify_paths();  // 使用系统证书
        
        beast::ssl_stream<beast::tcp_stream> stream(ioc, ctx);
        
        try {
            auto const results = resolver.resolve(ota_url.host, ota_url.port);
            beast::get_lowest_layer(stream).connect(results);
            
            // SSL 握手
            stream.handshake(ssl::stream_base::client);
            
            // 发送请求
            http::write(stream, req);
            
            // 读取响应
            beast::flat_buffer buffer;
            http::response<http::string_body> res;
            http::read(stream, buffer, res);
            
            // 关闭 SSL 连接
            beast::error_code ec;
            stream.shutdown(ec);
            
            if (res.result_int() < 200 || res.result_int() >= 300) {
                throw std::runtime_error("xiaozhi OTA request failed: HTTP " +
                                         std::to_string(res.result_int()) + " " +
                                         res.body());
            }
            
            LOG(INFO) << "[小智] OTA 响应: " << res.body();
            return boost::json::parse(res.body());
            
        } catch (std::exception const& e) {
            throw std::runtime_error("HTTPS request failed: " + std::string(e.what()));
        }
        
    } else {
        // HTTP 实现（原有代码）
        beast::tcp_stream stream{ ioc };
        stream.connect(resolver.resolve(ota_url.host, ota_url.port));
        
        http::write(stream, req);
        
        beast::flat_buffer buffer;
        http::response<http::string_body> res;
        http::read(stream, buffer, res);
        
        beast::error_code ec;
        stream.socket().shutdown(tcp::socket::shutdown_both, ec);
        
        if (res.result_int() < 200 || res.result_int() >= 300) {
            throw std::runtime_error("xiaozhi OTA request failed: HTTP " +
                                     std::to_string(res.result_int()) + " " +
                                     res.body());
        }
        
        LOG(INFO) << "[小智] OTA 响应: " << res.body();
        return boost::json::parse(res.body());
    }
}

void wait_for_activation_if_needed(boost::json::object const &ota_obj)
{
    auto *activation = ota_obj.if_contains("activation");
    if (!activation || !activation->is_object())
        return;

    auto const &activation_obj = activation->as_object();
    std::string code = json_string(activation_obj, "code");
    std::string message = json_string(activation_obj, "message");
    std::string challenge = json_string(activation_obj, "challenge");

    LOG(WARNING) << "[小智] 设备需要激活，code=" << code
                 << " challenge=" << challenge;
    std::cout << "\n[小智] 设备需要激活" << std::endl;
    if (!code.empty())
        std::cout << "激活码: " << code << std::endl;
    if (!message.empty())
        std::cout << "激活信息: " << message << std::endl;
    if (!challenge.empty())
        std::cout << "challenge: " << challenge << std::endl;
    std::cout << "请在小智控制台完成激活后按回车继续连接 WebSocket..."
              << std::endl;

    std::string ignored;
    std::getline(std::cin, ignored);
}

std::pair<std::string, std::string>
read_websocket_info(boost::json::value const &ota_response)
{
    if (!ota_response.is_object())
        throw std::runtime_error("xiaozhi OTA response is not a JSON object");
    auto const &root = ota_response.as_object();
    auto *websocket = root.if_contains("websocket");
    if (!websocket || !websocket->is_object()) {
        throw std::runtime_error(
            "xiaozhi OTA response missing websocket object");
    }
    auto const &ws_obj = websocket->as_object();
    std::string url = json_string(ws_obj, "url");
    std::string token = json_string(ws_obj, "token");
    if (url.empty() || token.empty()) {
        throw std::runtime_error(
            "xiaozhi OTA response missing websocket.url or websocket.token");
    }
    return { url, token };
}
} // namespace

XiaozhiRealtimeTransport::XiaozhiRealtimeTransport(
    boost::json::value &config_jv)
    : ctx_(ssl::context::tlsv12_client)
{
    connect(config_jv);
    read_loop();
}

void XiaozhiRealtimeTransport::set_text_message_handler(
    std::function<void(std::string)> on_message)
{
    text_message_handler_ = std::move(on_message);
}

void XiaozhiRealtimeTransport::set_binary_message_handler(
    std::function<void(std::vector<uint8_t>)> on_message)
{
    binary_message_handler_ = std::move(on_message);
}

std::string const &XiaozhiRealtimeTransport::device_id() const noexcept
{
    return device_id_;
}

std::string const &XiaozhiRealtimeTransport::client_id() const noexcept
{
    return client_id_;
}

void XiaozhiRealtimeTransport::connect(boost::json::value &config_jv)
{
    auto const &cfg = xiaozhi_config(config_jv);
    std::string ota_host = json_string(cfg, "ota_host");
    std::string ota_port = json_string(cfg, "ota_port");
    char hostname[256];
    if (gethostname(hostname, sizeof(hostname)) == 0) {
        printf("主机名: %s\n", hostname);
    } else {
        perror("gethostname 失败");
    }
    std::string client_id = hostname;
    std::string protocol_version = json_string(cfg, "protocol_version", "1");

    auto identity = detect_network_identity();
    std::string device_id =
        identity.mac.empty() ? json_string(cfg, "device_id") : identity.mac;
    std::string ip = identity.ip.empty() ? json_string(cfg, "ip", "0.0.0.0")
                                         : identity.ip;

    if (ota_host.empty())
        throw std::runtime_error("xiaozhi.ota_host is required");
    if (ota_port.empty())
        throw std::runtime_error("xiaozhi.ota_port is required");
    if (device_id.empty())
        throw std::runtime_error("failed to detect device MAC address");

    device_id_ = device_id;
    client_id_ = client_id;

    try {
        auto ota_url = parse_url(ota_host, ota_port);
        auto ota_response =
            post_ota_request(ota_url, device_id, client_id, ip);
        if (!ota_response.is_object()) {
            throw std::runtime_error(
                "xiaozhi OTA response is not a JSON object");
        }
        wait_for_activation_if_needed(ota_response.as_object());
        auto [websocket_url, token] = read_websocket_info(ota_response);

        auto ws_url = parse_url(
            websocket_url, websocket_url.rfind("wss://", 0) == 0 ? "443"
                                                                  : "80");
        std::string query =
            "authorization=" + form_url_encode("Bearer " + token) +
            "&device-id=" + form_url_encode(device_id) +
            "&client-id=" + form_url_encode(client_id);
            "&client-id=" + form_url_encode(client_id);
        std::string target = append_query(ws_url.target, query);

        LOG(INFO) << "正在连接小智实时语音对话: " << ws_url.host << target;
        std::cout << "正在连接小智实时语音对话" << std::endl;
        tcp::resolver resolver{ ioc_ };
        auto const results = resolver.resolve(ws_url.host, ws_url.port);

        struct HeaderDecorator {
            std::string protocol_version;
            void operator()(websocket::request_type &req) const
            {
                req.set(boost::beast::http::field::user_agent,
                        "BoostBeastClient");
                req.set("Protocol-Version", protocol_version);
            }
        };

        if (ws_url.scheme == "ws") {
            plain_ws_ =
                std::make_unique<websocket::stream<beast::tcp_stream>>(ioc_);
            beast::get_lowest_layer(*plain_ws_).connect(results);
            plain_ws_->set_option(websocket::stream_base::decorator(
                HeaderDecorator{ protocol_version }));
            plain_ws_->handshake(ws_url.host, target);
        } else if (ws_url.scheme == "wss") {
            ssl_ws_ = std::make_unique<
                websocket::stream<beast::ssl_stream<beast::tcp_stream>>>(
                ioc_, ctx_);
            beast::get_lowest_layer(*ssl_ws_).connect(results);
            if (!SSL_set_tlsext_host_name(
                    ssl_ws_->next_layer().native_handle(),
                    ws_url.host.c_str())) {
                throw boost::system::system_error(
                    static_cast<int>(::ERR_get_error()),
                    boost::asio::error::get_ssl_category());
            }
            ssl_ws_->next_layer().handshake(ssl::stream_base::client);
            ssl_ws_->set_option(websocket::stream_base::decorator(
                HeaderDecorator{ protocol_version }));
            ssl_ws_->handshake(ws_url.host, target);
        } else {
            throw std::runtime_error("unsupported xiaozhi websocket scheme: " +
                                     ws_url.scheme);
        }

        LOG(INFO) << "成功连接小智实时语音对话: " << ws_url.host << target;
        std::cout << "成功连接小智实时语音对话" << std::endl;
    } catch (std::exception const &e) {
        LOG(ERROR) << "小智 WebSocket 握手失败: " << e.what();
        std::cout << "小智 WebSocket 握手失败: " << e.what() << std::endl;
        throw;
    }
}

void XiaozhiRealtimeTransport::run()
{
    try {
        ioc_.run();
    } catch (std::exception const &e) {
        LOG(ERROR) << "小智 IO 上下文运行异常: " << e.what();
    }
}

void XiaozhiRealtimeTransport::stop()
{
    beast::error_code ec;
    if (plain_ws_) {
        plain_ws_->close(websocket::close_code::normal, ec);
        beast::get_lowest_layer(*plain_ws_).socket().close(ec);
    } else if (ssl_ws_) {
        ssl_ws_->close(websocket::close_code::normal, ec);
        ssl_ws_->next_layer().next_layer().socket().close(ec);
    }
    if (ec) {
        LOG(ERROR) << "小智 WebSocket 关闭失败: " << ec.message();
    } else {
        LOG(INFO) << "小智 WebSocket 已关闭";
    }
    ioc_.stop();
    thread_pool_.join();
}

void XiaozhiRealtimeTransport::write_json(boost::json::value const &message)
{
    write_text(boost::json::serialize(message));
}

void XiaozhiRealtimeTransport::write_text(std::string message)
{
    boost::asio::post(ioc_, [this, message = std::move(message)]() mutable {
        beast::error_code ec;
        if (plain_ws_) {
            plain_ws_->text(true);
            plain_ws_->write(boost::asio::buffer(message), ec);
        } else if (ssl_ws_) {
            ssl_ws_->text(true);
            ssl_ws_->write(boost::asio::buffer(message), ec);
        } else {
            ec = websocket::error::closed;
        }
        if (ec) {
            LOG(ERROR) << "小智 WebSocket 文本发送失败: " << ec.message();
        } else {
            LOG(INFO) << "[小智发送文本消息]" << std::endl << message;
        }
    });
}

void XiaozhiRealtimeTransport::write_binary(std::vector<uint8_t> payload)
{
    boost::asio::post(ioc_, [this, payload = std::move(payload)]() mutable {
        beast::error_code ec;
        if (plain_ws_) {
            plain_ws_->binary(true);
            plain_ws_->write(boost::asio::buffer(payload), ec);
        } else if (ssl_ws_) {
            ssl_ws_->binary(true);
            ssl_ws_->write(boost::asio::buffer(payload), ec);
        } else {
            ec = websocket::error::closed;
        }
        if (ec) {
            LOG(ERROR) << "小智 WebSocket 二进制发送失败: " << ec.message();
        } else {
            LOG(INFO) << "[小智发送二进制音频] 字节数: " << payload.size();
        }
    });
}

void XiaozhiRealtimeTransport::read_loop()
{
    if (plain_ws_) {
        read_loop_plain();
    } else if (ssl_ws_) {
        read_loop_ssl();
    }
}

void XiaozhiRealtimeTransport::read_loop_plain()
{
    plain_ws_->async_read(buffer_, [this](beast::error_code ec,
                                          std::size_t /*bytes_transferred*/) {
        if (ec) {
            LOG(ERROR) << "小智 WebSocket 连接断开: " << ec.message();
            std::cerr << "小智 WebSocket 连接断开: " << ec.message()
                      << std::endl;
            return;
        }

        bool is_text = plain_ws_->got_text();
        if (is_text) {
            std::string message = beast::buffers_to_string(buffer_.data());
            buffer_.consume(buffer_.size());
            read_loop_plain();
            net::post(strand_, [this, message = std::move(message)]() mutable {
                if (text_message_handler_)
                    text_message_handler_(std::move(message));
            });
            return;
        }

        std::string bytes = beast::buffers_to_string(buffer_.data());
        std::vector<uint8_t> payload(bytes.begin(), bytes.end());
        buffer_.consume(buffer_.size());
        read_loop_plain();
        net::post(strand_, [this, payload = std::move(payload)]() mutable {
            if (binary_message_handler_)
                binary_message_handler_(std::move(payload));
        });
    });
}

void XiaozhiRealtimeTransport::read_loop_ssl()
{
    ssl_ws_->async_read(buffer_, [this](beast::error_code ec,
                                        std::size_t /*bytes_transferred*/) {
        if (ec) {
            LOG(ERROR) << "小智 WebSocket 连接断开: " << ec.message();
            std::cerr << "小智 WebSocket 连接断开: " << ec.message()
                      << std::endl;
            return;
        }

        bool is_text = ssl_ws_->got_text();
        if (is_text) {
            std::string message = beast::buffers_to_string(buffer_.data());
            buffer_.consume(buffer_.size());
            read_loop_ssl();
            net::post(strand_, [this, message = std::move(message)]() mutable {
                if (text_message_handler_)
                    text_message_handler_(std::move(message));
            });
            return;
        }

        std::string bytes = beast::buffers_to_string(buffer_.data());
        std::vector<uint8_t> payload(bytes.begin(), bytes.end());
        buffer_.consume(buffer_.size());
        read_loop_ssl();
        net::post(strand_, [this, payload = std::move(payload)]() mutable {
            if (binary_message_handler_)
                binary_message_handler_(std::move(payload));
        });
    });
}

} // namespace konodoki
