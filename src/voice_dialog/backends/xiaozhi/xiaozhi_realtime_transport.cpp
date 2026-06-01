#include "xiaozhi_realtime_transport.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <iomanip>
#include <ifaddrs.h>
#include <ixwebsocket/IXHttpClient.h>
#include <ixwebsocket/IXSocketTLSOptions.h>
#include <net/if.h>
#include <netpacket/packet.h>
#include <ng-log/logging.h>
#include <sstream>
#include <stdexcept>
#include <unistd.h>
#include <utility>

namespace konodoki
{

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

std::string json_string(nlohmann::json const &value, char const *key,
                        std::string fallback = {})
{
    if (!value.is_object())
        return fallback;
    auto found = value.find(key);
    if (found == value.end() || !found->is_string())
        return fallback;
    return found->get<std::string>();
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

std::string full_url(UrlParts const &parts)
{
    return parts.scheme + "://" + parts.host + ":" + parts.port +
           parts.target;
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

nlohmann::json make_ota_payload(std::string const &ip,
                            std::string const &mac,
                            std::string const &client_id)
{
    nlohmann::json application;
    application["name"] = client_id;
    application["version"] = "1.0.0";
    application["compile_time"] = current_compile_time();
    application["idf_version"] = "4.4.3";
    application["elf_sha256"] =
        "1234567890abcdef1234567890abcdef1234567890abcdef";

    nlohmann::json ota;
    ota["label"] = client_id;

    nlohmann::json board;
    board["type"] = client_id;
    board["ssid"] = client_id;
    board["rssi"] = 0;
    board["channel"] = 0;
    board["ip"] = ip;
    board["mac"] = mac;

    nlohmann::json chip_info;
    chip_info["model"] = 0;
    chip_info["cores"] = 0;
    chip_info["revision"] = 0;
    chip_info["features"] = 0;

    nlohmann::json partition;
    partition["label"] = "";
    partition["type"] = 0;
    partition["subtype"] = 0;
    partition["address"] = 0;
    partition["size"] = 0;

    nlohmann::json partition_table;
    partition_table.emplace_back(std::move(partition));

    nlohmann::json payload;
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

nlohmann::json post_ota_request(UrlParts const &ota_url,
                      std::string const &device_id,
                      std::string const &client_id,
                      std::string const &ip)
{
    if (ota_url.scheme != "http" && ota_url.scheme != "https") {
        throw std::runtime_error(
            "xiaozhi ota_host currently supports http:// or https:// URLs");
    }

    ix::HttpClient client;
    ix::SocketTLSOptions tls_options;
    tls_options.caFile = "NONE";
    tls_options.disable_hostname_validation = true;
    client.setTLSOptions(tls_options);

    auto args = client.createRequest();
    args->connectTimeout = 20;
    args->transferTimeout = 60;
    args->compress = false;
    args->extraHeaders["Accept"] = "*/*";
    args->extraHeaders["Accept-Language"] = "zh-CN,zh;q=0.9";
    args->extraHeaders["Connection"] = "keep-alive";
    args->extraHeaders["Content-Type"] = "application/json";
    args->extraHeaders["User-Agent"] =
        "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/147.0.0.0 Safari/537.36";
    args->extraHeaders["Device-Id"] = device_id;
    args->extraHeaders["Client-Id"] = client_id;

    auto body = make_ota_payload(ip, device_id, client_id).dump();
    auto response = client.post(full_url(ota_url), body, args);
    if (!response || response->errorCode != ix::HttpErrorCode::Ok) {
        throw std::runtime_error("xiaozhi OTA request failed: " +
                                 (response ? response->errorMsg
                                           : "no response"));
    }
    if (response->statusCode < 200 || response->statusCode >= 300) {
        throw std::runtime_error("xiaozhi OTA request failed: HTTP " +
                                 std::to_string(response->statusCode) + " " +
                                 response->body);
    }

    return nlohmann::json::parse(response->body);
}

void emit_status(XiaozhiRealtimeTransport::StatusHandler const &handler,
                 std::string text)
{
    if (handler) {
        handler(std::move(text));
    }
}

void wait_for_activation_if_needed(
    nlohmann::json const &ota_obj,
    XiaozhiRealtimeTransport::StatusHandler const &status_handler,
    XiaozhiRealtimeTransport::WaitForUserHandler const &wait_for_user_handler)
{
    if (!ota_obj.is_object())
        return;
    auto activation = ota_obj.find("activation");
    if (activation == ota_obj.end() || !activation->is_object())
        return;

    auto const &activation_obj = *activation;
    std::string code = json_string(activation_obj, "code");
    std::string message = json_string(activation_obj, "message");
    std::string challenge = json_string(activation_obj, "challenge");

    emit_status(status_handler, "[小智] 设备需要激活");
    if (!code.empty())
        emit_status(status_handler, "激活码: " + code);
    if (!message.empty())
        emit_status(status_handler, "激活信息: " + message);
    if (!challenge.empty())
        emit_status(status_handler, "challenge: " + challenge);
    emit_status(status_handler,
                "请在小智控制台完成激活后按回车继续连接 WebSocket...");

    if (!wait_for_user_handler) {
        throw std::runtime_error(
            "xiaozhi activation required but no wait callback is configured");
    }
    wait_for_user_handler();
}

std::pair<std::string, std::string>
read_websocket_info(nlohmann::json const &ota_response)
{
    if (!ota_response.is_object())
        throw std::runtime_error("xiaozhi OTA response is not a JSON object");
    auto const &root = ota_response;
    auto websocket = root.find("websocket");
    if (websocket == root.end() || !websocket->is_object()) {
        throw std::runtime_error(
            "xiaozhi OTA response missing websocket object");
    }
    auto const &ws_obj = *websocket;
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
    XiaozhiConnectionConfig config)
    : config_(std::move(config))
    , client_("小智")
{
    client_.set_text_handler([this](std::string message) {
        if (text_message_handler_) {
            text_message_handler_(std::move(message));
        }
    });
    client_.set_binary_handler([this](std::vector<uint8_t> payload) {
        if (binary_message_handler_) {
            binary_message_handler_(std::move(payload));
        }
    });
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

void XiaozhiRealtimeTransport::set_status_handler(StatusHandler on_status)
{
    status_handler_ = std::move(on_status);
}

void XiaozhiRealtimeTransport::set_wait_for_user_handler(
    WaitForUserHandler on_wait)
{
    wait_for_user_handler_ = std::move(on_wait);
}

std::string const &XiaozhiRealtimeTransport::device_id() const noexcept
{
    return device_id_;
}

std::string const &XiaozhiRealtimeTransport::client_id() const noexcept
{
    return client_id_;
}

void XiaozhiRealtimeTransport::connect()
{
    char hostname[256]{};
    if (gethostname(hostname, sizeof(hostname)) != 0) {
        LOG(WARNING) << "gethostname 失败: " << std::strerror(errno);
    }
    std::string client_id = hostname;

    auto identity = detect_network_identity();
    std::string device_id = identity.mac.empty() ? config_.device_id :
                                                   identity.mac;
    std::string ip = identity.ip.empty() ? config_.ip : identity.ip;

    if (config_.ota_host.empty())
        throw std::runtime_error("xiaozhi.ota_host is required");
    if (config_.ota_port.empty())
        throw std::runtime_error("xiaozhi.ota_port is required");
    if (device_id.empty())
        throw std::runtime_error("failed to detect device MAC address");

    device_id_ = device_id;
    client_id_ = client_id;

    auto ota_url = parse_url(config_.ota_host, config_.ota_port);
    auto ota_response = post_ota_request(ota_url, device_id, client_id, ip);
    if (!ota_response.is_object()) {
        throw std::runtime_error("xiaozhi OTA response is not a JSON object");
    }
    wait_for_activation_if_needed(ota_response, status_handler_,
                                  wait_for_user_handler_);
    auto [websocket_url, token] = read_websocket_info(ota_response);

    auto ws_url = parse_url(
        websocket_url, websocket_url.rfind("wss://", 0) == 0 ? "443" : "80");
    std::string query =
        "authorization=" + form_url_encode("Bearer " + token) +
        "&device-id=" + form_url_encode(device_id) +
        "&client-id=" + form_url_encode(client_id);
    ws_url.target = append_query(ws_url.target, query);

    voice_dialog::RealtimeWsClient::Headers headers;
    headers["User-Agent"] = "bxi-voice";
    headers["Protocol-Version"] = config_.protocol_version;

    client_.connect(full_url(ws_url), std::move(headers));
}

void XiaozhiRealtimeTransport::run()
{
    client_.run();
}

void XiaozhiRealtimeTransport::stop()
{
    client_.stop();
}

void XiaozhiRealtimeTransport::write_json(nlohmann::json const &message)
{
    write_text(message.dump());
}

void XiaozhiRealtimeTransport::write_text(std::string message)
{
    client_.send_text(std::move(message));
}

void XiaozhiRealtimeTransport::write_binary(std::vector<uint8_t> payload)
{
    client_.send_binary(std::move(payload));
}

} // namespace konodoki
