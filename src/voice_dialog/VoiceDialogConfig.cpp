#include "VoiceDialogConfig.hpp"
#include "CharacterManifestFile.hpp"

#include "VoiceBackendConfigRegistry.hpp"
#include "VoiceBackendRegistry.hpp"
#include "backends/doubao/doubao_config_reader.hpp"
#include "mbedtls_http_client.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <ng-log/logging.h>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace konodoki::voice_dialog
{

namespace
{
nlohmann::json load_json_file(std::string const &path)
{
    std::ifstream ifs(path);
    if (!ifs) {
        throw std::runtime_error("failed to open json file: " + path);
    }
    std::string content((std::istreambuf_iterator<char>(ifs)),
                        std::istreambuf_iterator<char>());
    return nlohmann::json::parse(content);
}

std::string dirname(std::string const &path)
{
    auto const pos = path.find_last_of("/\\");
    if (pos == std::string::npos) {
        return ".";
    }
    if (pos == 0) {
        return path.substr(0, 1);
    }
    return path.substr(0, pos);
}

void annotate_config_dir(nlohmann::json &config,
                         std::string const &config_file_path)
{
    if (!config.is_object()) {
        return;
    }

    if (!config.contains("_config_dir")) {
        config["_config_dir"] = dirname(config_file_path);
    }
}

nlohmann::json extract_session_config(nlohmann::json const &config)
{
    if (config.is_object()) {
        auto session = config.find("session");
        if (session != config.end()) {
            return *session;
        }
    }
    return config;
}

nlohmann::json object_field(nlohmann::json const &obj, char const *key)
{
    if (!obj.is_object())
        return {};
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_object())
        return {};
    return *value;
}

std::string string_field(nlohmann::json const &obj, char const *key,
                         std::string fallback = {})
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_string())
        return fallback;
    return value->get<std::string>();
}

std::vector<std::string> string_array_field(nlohmann::json const &obj,
                                            char const *key)
{
    std::vector<std::string> result;
    if (!obj.is_object())
        return result;
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_array())
        return result;
    for (auto const &item : *value) {
        if (item.is_string())
            result.emplace_back(item.get<std::string>());
    }
    return result;
}

bool bool_field(nlohmann::json const &obj, char const *key, bool fallback)
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_boolean())
        return fallback;
    return value->get<bool>();
}

int int_field(nlohmann::json const &obj, char const *key, int fallback)
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end())
        return fallback;
    if (value->is_number_integer() || value->is_number_unsigned())
        return value->get<int>();
    return fallback;
}

int positive_int_field(nlohmann::json const &obj, char const *key,
                       int fallback)
{
    int value = int_field(obj, key, fallback);
    return value > 0 ? value : fallback;
}

float float_field(nlohmann::json const &obj, char const *key,
                  float fallback)
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end())
        return fallback;
    if (value->is_number())
        return value->get<float>();
    return fallback;
}

std::string lowercase_ascii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) {
                       return static_cast<char>(std::tolower(ch));
                   });
    return value;
}


std::string http_config_scheme(std::string scheme, std::string const &port)
{
    scheme = lowercase_ascii(std::move(scheme));
    if (scheme == "wss") {
        return "https";
    }
    if (scheme == "ws") {
        return "http";
    }
    if (scheme == "http" || scheme == "https") {
        return scheme;
    }
    return port == "443" ? "https" : "http";
}

std::string url_host_port(std::string const &scheme,
                          std::string const &host,
                          std::string const &port)
{
    if (port.empty() || (scheme == "https" && port == "443") ||
        (scheme == "http" && port == "80")) {
        return host;
    }
    return host + ":" + port;
}

std::string config_api_url(nlohmann::json const &connection_json)
{
    auto const ws_config = object_field(connection_json, "ws_connect_config");
    auto explicit_url = string_field(connection_json, "config_api_url",
                                     string_field(ws_config,
                                                  "config_api_url"));
    if (!explicit_url.empty()) {
        return explicit_url;
    }

    auto const host = string_field(ws_config, "host");
    if (host.empty()) {
        return {};
    }
    auto const port = string_field(ws_config, "port");
    auto const scheme = http_config_scheme(
        string_field(ws_config, "scheme", string_field(ws_config, "protocol")),
        port);
    auto target = string_field(ws_config, "config_api_target",
                               "/api/config/get");
    if (target.empty()) {
        target = "/api/config/get";
    } else if (target.front() != '/') {
        target.insert(target.begin(), '/');
    }

    return scheme + "://" + url_host_port(scheme, host, port) + target;
}

std::string config_api_tls_version(nlohmann::json const &connection_json)
{
    auto const ws_config = object_field(connection_json, "ws_connect_config");
    auto const tls_config = object_field(ws_config, "tls");
    return string_field(tls_config, "version",
                        string_field(ws_config, "tls_version"));
}

std::string config_api_robot_key(std::string const &backend_id,
                                 nlohmann::json const &connection_json)
{
    if (backend_id == "bxi") {
        return ::konodoki::make_doubao_config_robot_key(connection_json);
    }

    auto const ws_config = object_field(connection_json, "ws_connect_config");
    auto const headers = object_field(ws_config, "headers");
    return string_field(headers, "X-Api-Robot-Key");
}

std::string config_api_access_key(std::string const &backend_id,
                                  nlohmann::json const &connection_json)
{
    if (backend_id == "bxi") {
        return ::konodoki::make_doubao_config_access_key(connection_json);
    }

    auto const ws_config = object_field(connection_json, "ws_connect_config");
    auto const headers = object_field(ws_config, "headers");
    return string_field(headers, "X-Api-Access-Key");
}

void merge_json_override(nlohmann::json &base, nlohmann::json const &patch)
{
    if (!base.is_object() || !patch.is_object()) {
        base = patch;
        return;
    }

    for (auto const &item : patch.items()) {
        auto found = base.find(item.key());
        if (found != base.end() && found->is_object() &&
            item.value().is_object()) {
            merge_json_override(*found, item.value());
        } else {
            base[item.key()] = item.value();
        }
    }
}

std::string normalize_cloud_wakeword(nlohmann::json const &value)
{
    if (value.is_string()) {
        return value.get<std::string>();
    }
    if (value.is_array()) {
        std::ostringstream oss;
        bool first = true;
        for (auto const &item : value) {
            if (!item.is_string()) {
                continue;
            }
            if (!first) {
                oss << '\n';
            }
            oss << item.get<std::string>();
            first = false;
        }
        return oss.str();
    }
    if (value.is_object()) {
        for (auto const *key : { "keywords", "wakeword", "text", "value" }) {
            auto found = value.find(key);
            if (found == value.end()) {
                continue;
            }
            auto normalized = normalize_cloud_wakeword(*found);
            if (!normalized.empty()) {
                return normalized;
            }
        }
    }
    return {};
}

std::string cloud_config_wakeword(nlohmann::json const &cloud_config)
{
    if (!cloud_config.is_object()) {
        return {};
    }
    for (auto const *key : { "wakeword", "wake_word" }) {
        auto found = cloud_config.find(key);
        if (found == cloud_config.end()) {
            continue;
        }
        auto normalized = normalize_cloud_wakeword(*found);
        if (!normalized.empty()) {
            return normalized;
        }
    }
    return {};
}

bool apply_cloud_wakeword_override(nlohmann::json &connection_json,
                                   nlohmann::json const &cloud_config)
{
    auto wakeword = cloud_config_wakeword(cloud_config);
    if (wakeword.empty() || !connection_json.is_object()) {
        return false;
    }

    auto &wake_obj = connection_json["wake_word"];
    if (!wake_obj.is_object()) {
        wake_obj = nlohmann::json::object();
    }

    wake_obj["keywords"] = std::move(wakeword);
    wake_obj.erase("keywords_file");
    if (auto model = wake_obj.find("model");
        model != wake_obj.end() && model->is_object()) {
        model->erase("keywords_file");
    }
    LOG(INFO) << "已应用云端 wakeword 配置";
    return true;
}

bool apply_cloud_bxi_override(std::string const &config_file_path,
                              nlohmann::json &connection_json,
                              nlohmann::json &session_json,
                              nlohmann::json const &cloud_config)
{
    if (!cloud_config.is_object()) {
        return false;
    }

    auto bxi = cloud_config.find("bxi");
    if (bxi == cloud_config.end()) {
        return false;
    }
    if (!bxi->is_object()) {
        LOG(WARNING) << "云端 config.bxi 不是 JSON 对象，忽略";
        return false;
    }

    merge_json_override(connection_json, *bxi);
    annotate_config_dir(connection_json, config_file_path);
    session_json = extract_session_config(connection_json);
    LOG(INFO) << "已应用云端 bxi 覆盖配置";
    return true;
}

bool apply_cloud_config_override(std::string const &config_file_path,
                                  nlohmann::json &connection_json,
                                  nlohmann::json &session_json)
{
    annotate_config_dir(connection_json, config_file_path);

    auto const backend_id = string_field(connection_json, "voice_provider",
                                         "bxi");
    if (backend_id != "bxi") {
        return false;
    }

    auto const url = config_api_url(connection_json);
    if (url.empty()) {
        return false;
    }

    std::string robot_key;
    std::string access_key;
    try {
        robot_key = config_api_robot_key(backend_id, connection_json);
        access_key = config_api_access_key(backend_id, connection_json);
    } catch (std::exception const &e) {
        LOG(WARNING) << "云端配置跳过：生成认证 header 失败: "
                     << e.what();
        return false;
    }
    if (robot_key.empty()) {
        LOG(WARNING) << "云端配置跳过：X-Api-Robot-Key 为空";
        return false;
    }
    if (access_key.empty()) {
        LOG(WARNING) << "云端配置跳过：X-Api-Access-Key 为空";
        return false;
    }

    try {
        MbedTlsHttpClient::Headers headers;
        headers["Accept"] = "application/json";
        headers["Content-Type"] = "application/json";
        headers["User-Agent"] = "bxi-voice-config-client/1.0";

        nlohmann::json request;
        request["robot_key"] = robot_key;
        request["access_key"] = access_key;
        request["headers"]["X-Api-Robot-Key"] = std::move(robot_key);
        request["headers"]["X-Api-Access-Key"] = std::move(access_key);

        MbedTlsHttpClient client(config_api_tls_version(connection_json));
        auto response = client.post(url, std::move(headers), request.dump());
        if (response.status_code < 200 || response.status_code >= 300) {
            LOG(WARNING) << "云端配置读取失败：HTTP "
                         << response.status_code;
            return false;
        }

        auto payload = nlohmann::json::parse(response.body);
        auto ok = payload.find("ok");
        if (ok == payload.end() || !ok->is_boolean() || !ok->get<bool>()) {
            LOG(WARNING) << "云端配置读取失败：服务端未返回 ok=true";
            return false;
        }

        auto config = payload.find("config");
        if (config == payload.end() || !config->is_object()) {
            LOG(WARNING) << "云端配置读取失败：服务端未返回 config";
            return false;
        }

        bool applied = apply_cloud_bxi_override(config_file_path,
                                                connection_json,
                                                session_json, *config);
        applied = apply_cloud_wakeword_override(connection_json, *config) ||
                  applied;
        if (!applied) {
            LOG(WARNING) << "云端配置未包含可应用字段：bxi/wakeword";
        }
        return applied;
    } catch (std::exception const &e) {
        LOG(WARNING) << "云端配置读取失败，继续使用本地配置: "
                     << e.what();
        return false;
    }
}

bool is_supported_pcm16_format(std::string const &format)
{
    return format == "pcm_s16le" || format == "pcm16" ||
           format == "s16le";
}

WakeWordConfig read_wake_word_config(nlohmann::json const &config)
{
    WakeWordConfig cfg;
    if (!config.is_object())
        return cfg;

    auto wake_obj = object_field(config, "wake_word");
    if (wake_obj.empty())
        return cfg;

    cfg.enabled = bool_field(wake_obj, "enabled", cfg.enabled);
    cfg.flush_wake_preroll =
        bool_field(wake_obj, "flush_wake_preroll", cfg.flush_wake_preroll);
    cfg.gate_callback =
        bool_field(wake_obj, "gate_callback", cfg.gate_callback);
    cfg.engine = string_field(wake_obj, "engine", cfg.engine);
    cfg.onnx_provider =
        string_field(wake_obj, "onnx_provider", cfg.onnx_provider);
    cfg.sample_rate = int_field(wake_obj, "sample_rate", cfg.sample_rate);
    cfg.feature_dim = int_field(wake_obj, "feature_dim", cfg.feature_dim);
    cfg.num_threads = int_field(wake_obj, "num_threads", cfg.num_threads);
    cfg.max_active_paths =
        int_field(wake_obj, "max_active_paths", cfg.max_active_paths);
    cfg.num_trailing_blanks =
        int_field(wake_obj, "num_trailing_blanks",
                  cfg.num_trailing_blanks);
    cfg.preroll_ms = int_field(wake_obj, "preroll_ms", cfg.preroll_ms);
    cfg.speaker_idle_timeout_ms =
        int_field(wake_obj, "speaker_idle_timeout_ms",
                  cfg.speaker_idle_timeout_ms);
    cfg.keywords_score =
        float_field(wake_obj, "keywords_score", cfg.keywords_score);
    cfg.keywords_threshold =
        float_field(wake_obj, "keywords_threshold", cfg.keywords_threshold);
    cfg.debug = bool_field(wake_obj, "debug", cfg.debug);

    auto model_obj = object_field(wake_obj, "model");
    auto const &model = model_obj.empty() ? wake_obj : model_obj;
    cfg.encoder = string_field(model, "encoder", cfg.encoder);
    cfg.decoder = string_field(model, "decoder", cfg.decoder);
    cfg.joiner = string_field(model, "joiner", cfg.joiner);
    cfg.tokens = string_field(model, "tokens", cfg.tokens);
    cfg.model_type = string_field(model, "model_type", cfg.model_type);
    cfg.keywords_file =
        string_field(wake_obj, "keywords_file",
                     string_field(model, "keywords_file",
                                  cfg.keywords_file));
    cfg.keywords =
        string_field(wake_obj, "keywords",
                     string_field(model, "keywords", cfg.keywords));
    return cfg;
}

AudioDeviceConfig read_audio_device_config(nlohmann::json const &config)
{
    AudioDeviceConfig cfg;
    if (!config.is_object())
        return cfg;

    auto audio_obj = object_field(config, "audio_device");
    if (audio_obj.empty())
        return cfg;

    std::string shared_device =
        string_field(audio_obj, "device_name",
                     string_field(audio_obj, "device", {}));
    if (!shared_device.empty()) {
        cfg.input_device_name = shared_device;
        cfg.output_device_name = shared_device;
    }

    cfg.input_device_name =
        string_field(audio_obj, "input_device_name",
                     string_field(audio_obj, "input_device",
                                  string_field(audio_obj, "input",
                                               cfg.input_device_name)));
    cfg.output_device_name =
        string_field(audio_obj, "output_device_name",
                     string_field(audio_obj, "output_device",
                                  string_field(audio_obj, "output",
                                               cfg.output_device_name)));
    return cfg;
}

VoiceDialogAudioKeepaliveConfig
read_audio_keepalive_config(nlohmann::json const &config)
{
    VoiceDialogAudioKeepaliveConfig cfg;
    if (!config.is_object())
        return cfg;

    bool configured = false;
    if (auto value = config.find("audio_keepalive"); value != config.end()) {
        configured = true;
        if (value->is_boolean()) {
            cfg.enabled = value->get<bool>();
        } else if (value->is_object()) {
            cfg.enabled = bool_field(*value, "enabled", true);
            cfg.interval_ms = positive_int_field(*value, "interval_ms",
                                                 cfg.interval_ms);
            int interval_seconds =
                positive_int_field(*value, "interval_seconds", 0);
            if (cfg.interval_ms <= 0 && interval_seconds > 0)
                cfg.interval_ms = interval_seconds * 1000;
            cfg.frame_samples = positive_int_field(*value, "frame_samples",
                                                   cfg.frame_samples);
        }
    }

    if (auto value = config.find("audio_keepalive_interval_ms");
        value != config.end()) {
        configured = true;
        if ((value->is_number_integer() || value->is_number_unsigned()) &&
            value->get<int>() > 0) {
            cfg.enabled = true;
            cfg.interval_ms = value->get<int>();
        }
    }

    if (!configured) {
        auto session = object_field(config, "session");
        auto dialog = object_field(session, "dialog");
        auto extra = object_field(dialog, "extra");
        if (string_field(extra, "input_mod") == "keep_alive") {
            cfg.enabled = true;
            cfg.interval_ms = 5000;
        }
    }

    if (cfg.interval_ms <= 0) {
        cfg.enabled = false;
    }
    return cfg;
}

McpLoaderConfig read_mcp_loader_config(nlohmann::json const &config)
{
    McpLoaderConfig cfg;
    auto mcp = object_field(config, "mcp");
    if (mcp.empty())
        return cfg;

    cfg.plugin_dirs = string_array_field(mcp, "plugin_dirs");
    std::string single_dir = string_field(mcp, "plugin_dir");
    if (!single_dir.empty())
        cfg.plugin_dirs.push_back(std::move(single_dir));

    cfg.plugins = string_array_field(mcp, "plugins");
    std::string single_plugin = string_field(mcp, "plugin");
    if (!single_plugin.empty())
        cfg.plugins.push_back(std::move(single_plugin));

    auto append_servers = [&cfg](nlohmann::json const &value) {
        if (!value.is_array())
            return;
        for (auto const &item : value) {
            if (!item.is_object())
                continue;
            McpStdioServerConfig server;
            server.name = string_field(item, "name");
            server.command = string_field(item, "command");
            server.args = string_array_field(item, "args");
            if (!server.command.empty())
                cfg.stdio_servers.push_back(std::move(server));
        }
    };

    if (auto stdio_servers = mcp.find("stdio_servers");
        stdio_servers != mcp.end()) {
        append_servers(*stdio_servers);
    }
    if (auto python_servers = mcp.find("python_servers");
        python_servers != mcp.end()) {
        append_servers(*python_servers);
    }
    return cfg;
}

VoiceDialogTtsAudioConfig
read_tts_audio_config(nlohmann::json const &session_config)
{
    VoiceDialogTtsAudioConfig cfg;
    if (session_config.is_object()) {
        if (auto tts = session_config.find("tts");
            tts != session_config.end() && tts->is_object()) {
            if (auto audio = tts->find("audio_config");
                audio != tts->end() && audio->is_object()) {
                cfg.sample_rate =
                    int_field(*audio, "sample_rate", cfg.sample_rate);
                cfg.channels =
                    int_field(*audio, "channel",
                              int_field(*audio, "channels",
                                        cfg.channels));
                cfg.format = lowercase_ascii(
                    string_field(*audio, "format", cfg.format));
            }
        }
    }

    if (cfg.sample_rate <= 0) {
        throw std::runtime_error(
            "tts.audio_config.sample_rate must be greater than 0");
    }
    if (cfg.channels != kVoiceDialogPcmChannels) {
        std::ostringstream oss;
        oss << "当前 AudioDevice 只支持单声道 TTS PCM，配置为 "
            << cfg.channels << " 声道";
        throw std::runtime_error(oss.str());
    }
    if (!is_supported_pcm16_format(cfg.format)) {
        throw std::runtime_error(
            "当前公共播放层只支持 pcm_s16le/pcm16 TTS 音频格式，配置为: " +
            cfg.format);
    }
    return cfg;
}

std::string read_backend_id(nlohmann::json const &config)
{
    return string_field(config, "voice_provider", "bxi");
}

VoiceBackendConfigParser &backend_config_parser_for(
    std::string const &backend_id)
{
    (void)VoiceDialogBackendRegistry::instance().find(backend_id);

    auto *parser = VoiceBackendConfigRegistry::instance().find(backend_id);
    if (!parser) {
        throw std::runtime_error("unknown voice_provider: " + backend_id);
    }
    return *parser;
}

VoiceDialogLoadedConfig build_config(std::string config_file_path,
                                     std::string session_file_path,
                                     nlohmann::json connection_json,
                                     nlohmann::json session_json)
{
    annotate_config_dir(connection_json, config_file_path);
    load_character_manifest_file(session_json,
        dirname(session_file_path.empty() ? config_file_path : session_file_path));

    VoiceDialogLoadedConfig cfg;
    cfg.config_file_path = std::move(config_file_path);
    cfg.session_file_path = std::move(session_file_path);
    cfg.backend_id = read_backend_id(connection_json);
    cfg.wake_word = read_wake_word_config(connection_json);
    cfg.audio_device = read_audio_device_config(connection_json);
    cfg.tts_audio = read_tts_audio_config(session_json);
    cfg.audio_keepalive = read_audio_keepalive_config(connection_json);
    cfg.mcp = read_mcp_loader_config(connection_json);

    VoiceBackendConfigInput backend_input{ cfg.config_file_path,
                                           dirname(cfg.config_file_path),
                                           connection_json, session_json };
    auto &backend_parser = backend_config_parser_for(cfg.backend_id);
    cfg.backend_connection =
        backend_parser.read_connection_config(backend_input);
    cfg.backend_turn = backend_parser.read_turn_config(backend_input);
    return cfg;
}
} // namespace

VoiceDialogLoadedConfig
VoiceDialogConfigLoader::load(std::string config_file_path) const
{
    auto connection_json = load_json_file(config_file_path);
    auto session_json = extract_session_config(connection_json);
    apply_cloud_config_override(config_file_path, connection_json,
                                 session_json);
    return build_config(std::move(config_file_path), {},
                        std::move(connection_json), std::move(session_json));
}

VoiceDialogLoadedConfig
VoiceDialogConfigLoader::load(std::string config_file_path,
                              std::string session_file_path) const
{
    auto connection_json = load_json_file(config_file_path);
    auto session_json = load_json_file(session_file_path);
    apply_cloud_config_override(config_file_path, connection_json,
                                 session_json);
    return build_config(std::move(config_file_path),
                        std::move(session_file_path),
                        std::move(connection_json), std::move(session_json));
}

} // namespace konodoki::voice_dialog
