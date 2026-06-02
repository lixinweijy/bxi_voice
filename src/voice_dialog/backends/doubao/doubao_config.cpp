#include "doubao_config_reader.hpp"

#include "util/uuid.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <ifaddrs.h>
#include <iomanip>
#include <memory>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include <net/if.h>
#include <netpacket/packet.h>
#include <ng-log/logging.h>
#include <sstream>
#include <stdexcept>
#include <unistd.h>
#include <vector>

namespace konodoki
{

namespace
{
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

std::string infer_scheme(std::string scheme, std::string const &port)
{
    if (!scheme.empty())
        return scheme;
    return port == "443" ? "wss" : "ws";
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

std::string mbedtls_error_string(int ret)
{
    std::array<char, 256> buffer{};
    mbedtls_strerror(ret, buffer.data(), buffer.size());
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
    if(value.empty()){
        value = read_text_file("/etc/machine-id");
    }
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
            << "无法读取 Machine-id，Doubao auth identity 使用 unknown-machine";
        machine_id = "unknown-machine-id";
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

std::string default_public_key_path(nlohmann::json const &config)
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
    mbedtls_pk_context key;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context ctr_drbg;
    mbedtls_pk_init(&key);
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&ctr_drbg);

    auto cleanup = [&]() {
        mbedtls_pk_free(&key);
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
    };

    int ret = mbedtls_pk_parse_public_keyfile(&key, public_key_file.c_str());
    if (ret != 0) {
        cleanup();
        throw std::runtime_error(
            "failed to parse public key file: " + public_key_file + ": " +
            mbedtls_error_string(ret));
    }
    if (!mbedtls_pk_can_do(&key, MBEDTLS_PK_RSA)) {
        cleanup();
        throw std::runtime_error("public key is not RSA: " + public_key_file);
    }
    ret = mbedtls_rsa_set_padding(mbedtls_pk_rsa(key), MBEDTLS_RSA_PKCS_V21,
                                  MBEDTLS_MD_SHA256);
    if (ret != 0) {
        cleanup();
        throw std::runtime_error("failed to configure RSA-OAEP SHA-256: " +
                                 mbedtls_error_string(ret));
    }

    static constexpr char kPersonalization[] = "bxi-voice-doubao-rsa-oaep";
    ret = mbedtls_ctr_drbg_seed(
        &ctr_drbg, mbedtls_entropy_func, &entropy,
        reinterpret_cast<unsigned char const *>(kPersonalization),
        sizeof(kPersonalization) - 1);
    if (ret != 0) {
        cleanup();
        throw std::runtime_error("failed to seed mbedTLS RNG: " +
                                 mbedtls_error_string(ret));
    }

    std::vector<unsigned char> encrypted(mbedtls_pk_get_len(&key));
    size_t encrypted_size = 0;
    ret = mbedtls_pk_encrypt(
        &key, reinterpret_cast<unsigned char const *>(plaintext.data()),
        plaintext.size(), encrypted.data(), &encrypted_size, encrypted.size(),
        mbedtls_ctr_drbg_random, &ctr_drbg);
    if (ret != 0) {
        cleanup();
        throw std::runtime_error("failed to RSA public encrypt: " +
                                 mbedtls_error_string(ret));
    }

    encrypted.resize(encrypted_size);
    cleanup();
    return base64_encode(encrypted.data(), encrypted.size());
}

void fill_generated_auth_headers(std::map<std::string, std::string> &headers,
                                 std::string const &public_key_file)
{
    auto access_key = headers.find("X-Api-Access-Key");
    auto robot_key = headers.find("X-Api-Robot-Key");
    auto connect_id = headers.find("X-Api-Connect-Id");
    auto const needs_access_key =
        access_key != headers.end() && !access_key->second.empty();
    auto const needs_robot_key =
        robot_key != headers.end() && robot_key->second.empty();
    auto const needs_connect_id =
        connect_id != headers.end() && connect_id->second.empty();
    if (!needs_access_key && !needs_robot_key && !needs_connect_id) {
        return;
    }

    std::string identity;
    if (needs_access_key || needs_robot_key) {
        identity = machine_identity();
    }
    if (needs_access_key) {
        access_key->second = rsa_public_encrypt_base64(public_key_file,
                                                      access_key->second);
    }
    if (needs_robot_key) {
        robot_key->second = rsa_public_encrypt_base64(public_key_file,
                                                      identity);
    }
    if (needs_connect_id) {
        connect_id->second = random_uuid_string();
    }
}

nlohmann::json const &required_object_field(nlohmann::json const &root,
                                                char const *key)
{
    if (!root.is_object()) {
        throw std::runtime_error("doubao config must be a JSON object");
    }

    auto value = root.find(key);
    if (value == root.end() || !value->is_object()) {
        throw std::runtime_error(std::string("doubao ") + key +
                                 " must be a JSON object");
    }
    return *value;
}
} // namespace

std::map<std::string, std::string> DoubaoConnectConfig::make_headers() const
{
    auto headers = header_template;
    if (generate_auth_headers) {
        fill_generated_auth_headers(headers, public_key_path);
    }
    return headers;
}


std::string make_doubao_config_robot_key(nlohmann::json const &config)
{
    if (!config.is_object()) {
        return {};
    }
    auto ws_config = config.find("ws_connect_config");
    if (ws_config == config.end() || !ws_config->is_object()) {
        return {};
    }
    auto headers = ws_config->find("headers");
    if (headers == ws_config->end() || !headers->is_object()) {
        return {};
    }
    auto robot_key = headers->find("X-Api-Robot-Key");
    if (robot_key == headers->end() || !robot_key->is_string()) {
        return {};
    }
    auto value = robot_key->get<std::string>();
    if (!value.empty()) {
        return value;
    }
    return rsa_public_encrypt_base64(default_public_key_path(config),
                                     machine_identity());
}

std::string make_doubao_config_access_key(nlohmann::json const &config)
{
    if (!config.is_object()) {
        return {};
    }
    auto ws_config = config.find("ws_connect_config");
    if (ws_config == config.end() || !ws_config->is_object()) {
        return {};
    }
    auto headers = ws_config->find("headers");
    if (headers == ws_config->end() || !headers->is_object()) {
        return {};
    }
    auto access_key = headers->find("X-Api-Access-Key");
    if (access_key == headers->end() || !access_key->is_string()) {
        return {};
    }
    auto value = access_key->get<std::string>();
    if (value.empty()) {
        return {};
    }
    return rsa_public_encrypt_base64(default_public_key_path(config), value);
}

DoubaoSessionTemplate::DoubaoSessionTemplate(std::string value)
    : value_(std::move(value))
{
}

std::string DoubaoSessionTemplate::start_payload(
    std::string const &dialog_id) const
{
    nlohmann::json payload;
    if (!value_.empty()) {
        payload = nlohmann::json::parse(value_);
    }
    if (!payload.is_object()) {
        payload = nlohmann::json::object();
    }

    auto dialog_value = payload.find("dialog_id");
    bool should_inherit_dialog =
        !dialog_id.empty() &&
        (dialog_value == payload.end() ||
         (dialog_value->is_string() &&
          dialog_value->get<std::string>().empty()));
    if (should_inherit_dialog || dialog_value == payload.end()) {
        payload["dialog_id"] = dialog_id;
    }

    return payload.dump();
}

DoubaoConfig read_doubao_config(nlohmann::json const &config)
{
    auto const &ws_config = required_object_field(config, "ws_connect_config");

    DoubaoConfig cfg;
    cfg.websocket.generate_auth_headers =
        json_string(config, "voice_provider", "bxi") == "bxi";
    cfg.websocket.host = json_string(ws_config, "host");
    cfg.websocket.port = json_string(ws_config, "port");
    cfg.websocket.target = json_string(ws_config, "target", "/");
    cfg.websocket.scheme = json_string(ws_config, "scheme");
    if (cfg.websocket.scheme.empty()) {
        cfg.websocket.scheme = json_string(ws_config, "protocol");
    }
    cfg.websocket.scheme =
        infer_scheme(cfg.websocket.scheme, cfg.websocket.port);
    cfg.websocket.public_key_path = default_public_key_path(config);
    cfg.websocket.tls_version = json_string(ws_config, "tls_version");
    if (auto tls = ws_config.find("tls");
        tls != ws_config.end() && tls->is_object()) {
        cfg.websocket.tls_version =
            json_string(*tls, "version", cfg.websocket.tls_version);
    }

    if (auto headers = ws_config.find("headers");
        headers != ws_config.end() && headers->is_object()) {
        for (auto const &item : headers->items()) {
            if (item.value().is_string()) {
                cfg.websocket.header_template[item.key()] =
                    item.value().get<std::string>();
            }
        }
    }

    if (cfg.websocket.host.empty() || cfg.websocket.port.empty()) {
        throw std::runtime_error(
            "doubao ws_connect_config.host/port is required");
    }
    if (cfg.websocket.target.empty()) {
        cfg.websocket.target = "/";
    }
    return cfg;
}

DoubaoTurnConfig read_doubao_turn_config(nlohmann::json const &session_json)
{
    DoubaoTurnConfig cfg;
    cfg.session_template = DoubaoSessionTemplate(session_json.dump());
    return cfg;
}

} // namespace konodoki
