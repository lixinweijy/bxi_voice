#include "voice_dialog/VoiceDialog.hpp"

#include "audio_resample.hpp"
#include "boost/json/serialize.hpp"
#include "voice_dialog/IVoiceDialogSessionFactory.hpp"
#include "voice_dialog/mcp/McpPluginLoader.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <sndfile.h>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace konodoki::voice_dialog
{

namespace
{
constexpr int kInternalPcmSampleRate = 16000;
constexpr int kInternalPcmChannels = 1;
constexpr int kInternalFrameSize = 320;
constexpr char kInternalPcmFormat[] = "pcm_s16le";

struct TtsAudioConfig {
    int sample_rate{ kInternalPcmSampleRate };
    int channels{ kInternalPcmChannels };
    std::string format{ kInternalPcmFormat };
};

struct AudioKeepaliveConfig {
    bool enabled{ false };
    int interval_ms{ 0 };
    int frame_samples{ kInternalFrameSize };
};

boost::json::value load_json_file(std::string const &path)
{
    std::ifstream ifs(path);
    if (!ifs) {
        throw std::runtime_error("failed to open json file: " + path);
    }
    std::string content((std::istreambuf_iterator<char>(ifs)),
                        std::istreambuf_iterator<char>());
    return boost::json::parse(content);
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

void annotate_config_dir(boost::json::value &config,
                         std::string const &config_file_path)
{
    if (!config.is_object()) {
        return;
    }

    auto &obj = config.as_object();
    if (!obj.if_contains("_config_dir")) {
        obj["_config_dir"] = dirname(config_file_path);
    }
}

boost::json::value extract_session_config(boost::json::value const &config)
{
    if (config.is_object()) {
        auto const &obj = config.as_object();
        if (auto *session = obj.if_contains("session")) {
            return *session;
        }
    }
    return config;
}

boost::json::object object_field(boost::json::object const &obj,
                                 char const *key)
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_object())
        return {};
    return value->as_object();
}

std::string string_field(boost::json::object const &obj, char const *key,
                         std::string fallback = {})
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_string())
        return fallback;
    return std::string(value->as_string().c_str());
}

bool bool_field(boost::json::object const &obj, char const *key, bool fallback)
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_bool())
        return fallback;
    return value->as_bool();
}

int int_field(boost::json::object const &obj, char const *key, int fallback)
{
    auto *value = obj.if_contains(key);
    if (!value)
        return fallback;
    if (value->is_int64())
        return static_cast<int>(value->as_int64());
    if (value->is_uint64())
        return static_cast<int>(value->as_uint64());
    return fallback;
}

int positive_int_field(boost::json::object const &obj, char const *key,
                       int fallback)
{
    int value = int_field(obj, key, fallback);
    return value > 0 ? value : fallback;
}

float float_field(boost::json::object const &obj, char const *key,
                  float fallback)
{
    auto *value = obj.if_contains(key);
    if (!value)
        return fallback;
    if (value->is_double())
        return static_cast<float>(value->as_double());
    if (value->is_int64())
        return static_cast<float>(value->as_int64());
    if (value->is_uint64())
        return static_cast<float>(value->as_uint64());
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

bool is_supported_pcm16_format(std::string const &format)
{
    return format == "pcm_s16le" || format == "pcm16" ||
           format == "s16le";
}

WakeWordConfig read_wake_word_config(boost::json::value const &config)
{
    WakeWordConfig cfg;
    if (!config.is_object())
        return cfg;

    auto const &root = config.as_object();
    auto wake_obj = object_field(root, "wake_word");
    if (wake_obj.empty())
        return cfg;

    cfg.enabled = bool_field(wake_obj, "enabled", cfg.enabled);
    cfg.flush_wake_preroll = bool_field(wake_obj, "flush_wake_preroll", cfg.flush_wake_preroll);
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

AudioDeviceConfig read_audio_device_config(boost::json::value const &config)
{
    AudioDeviceConfig cfg;
    if (!config.is_object())
        return cfg;

    auto const &root = config.as_object();
    auto audio_obj = object_field(root, "audio_device");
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

AudioKeepaliveConfig read_audio_keepalive_config(
    boost::json::value const &config)
{
    AudioKeepaliveConfig cfg;
    if (!config.is_object())
        return cfg;

    auto const &root = config.as_object();
    bool configured = false;
    if (auto *value = root.if_contains("audio_keepalive")) {
        configured = true;
        if (value->is_bool()) {
            cfg.enabled = value->as_bool();
        } else if (value->is_object()) {
            auto const &obj = value->as_object();
            cfg.enabled = bool_field(obj, "enabled", true);
            cfg.interval_ms = positive_int_field(obj, "interval_ms",
                                                 cfg.interval_ms);
            int interval_seconds =
                positive_int_field(obj, "interval_seconds", 0);
            if (cfg.interval_ms <= 0 && interval_seconds > 0)
                cfg.interval_ms = interval_seconds * 1000;
            cfg.frame_samples = positive_int_field(obj, "frame_samples",
                                                   cfg.frame_samples);
        }
    }

    if (auto *value = root.if_contains("audio_keepalive_interval_ms")) {
        configured = true;
        if (value->is_int64() && value->as_int64() > 0) {
            cfg.enabled = true;
            cfg.interval_ms = static_cast<int>(value->as_int64());
        } else if (value->is_uint64() && value->as_uint64() > 0) {
            cfg.enabled = true;
            cfg.interval_ms = static_cast<int>(value->as_uint64());
        }
    }

    if (!configured) {
        auto session = object_field(root, "session");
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

TtsAudioConfig read_tts_audio_config(boost::json::value const &session_config)
{
    TtsAudioConfig cfg;
    if (session_config.is_object()) {
        auto const &root = session_config.as_object();
        if (auto *tts = root.if_contains("tts"); tts && tts->is_object()) {
            auto const &tts_obj = tts->as_object();
            if (auto *audio = tts_obj.if_contains("audio_config");
                audio && audio->is_object()) {
                auto const &audio_obj = audio->as_object();
                cfg.sample_rate =
                    int_field(audio_obj, "sample_rate", cfg.sample_rate);
                cfg.channels =
                    int_field(audio_obj, "channel",
                              int_field(audio_obj, "channels",
                                        cfg.channels));
                cfg.format = lowercase_ascii(
                    string_field(audio_obj, "format", cfg.format));
            }
        }
    }

    if (cfg.sample_rate <= 0) {
        throw std::runtime_error(
            "tts.audio_config.sample_rate must be greater than 0");
    }
    if (cfg.channels != kInternalPcmChannels) {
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
} // namespace

VoiceDialog::VoiceDialog(std::string config_file, bool save_result,
                         VoiceDialogCustomReply custom_reply,
                         VoiceDialogResponseCallback response_cb,
                         std::string hello)
    : VoiceDialog(std::move(config_file),
                  VoiceDialogOptions(save_result, std::move(custom_reply),
                                     std::move(response_cb),
                                     std::move(hello)))
{
}

VoiceDialog::VoiceDialog(std::string config_file, std::string session_file,
                         bool save_result,
                         VoiceDialogCustomReply custom_reply,
                         VoiceDialogResponseCallback response_cb,
                         std::string hello)
    : VoiceDialog(std::move(config_file), std::move(session_file),
                  VoiceDialogOptions(save_result, std::move(custom_reply),
                                     std::move(response_cb),
                                     std::move(hello)))
{
}

VoiceDialog::VoiceDialog(std::string config_file, VoiceDialogOptions options)
    : config_file_path(std::move(config_file))
    , config_json(load_json_file(config_file_path))
    , session_json(extract_session_config(config_json))
    , audio_device_(kInternalPcmSampleRate, kInternalFrameSize, -1, true,
                    [this](bool isSpeech, AudioDeviceFrameType *micro,
                           size_t frameSize) {
                        Micro_upload(isSpeech, micro, frameSize);
                    },
                    read_wake_word_config(config_json),
                    [this](std::string keyword) {
                        if (session)
                            session->notify_wake_word_detected(
                                std::move(keyword));
                    },
                    read_audio_device_config(config_json))
    , save_result(options.save_result)
{
    annotate_config_dir(config_json, config_file_path);

    std::string backend_id = "doubao";
    if (config_json.is_object()) {
        auto const &root = config_json.as_object();
        if (auto *v = root.if_contains("voice_provider")) {
            if (v->is_string())
                backend_id = boost::json::value_to<std::string>(*v);
        }
    }

    auto *factory = VoiceDialogBackendRegistry::instance().find(backend_id);
    if (!factory) {
        LOG(ERROR) << "未注册的 voice_provider: " << backend_id
                   << "（请在 VoiceDialogBackendRegistry 注册对应工厂）";
        throw std::runtime_error("unknown voice_provider: " + backend_id);
    }

    if (save_result) {
        SF_INFO sfinfo;
        sfinfo.samplerate = kInternalPcmSampleRate;
        sfinfo.channels = kInternalPcmChannels;
        sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        sfinfo.frames = 0;
        output_sndfile = sf_open("wavs/result.wav", SFM_WRITE, &sfinfo);
        if (!output_sndfile) {
            LOG(ERROR) << "无法创建wav文件" << std::endl;
        }
    }
    tts_frame_buf_ = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[kInternalFrameSize]);
    auto tts_audio_config = read_tts_audio_config(session_json);
    tts_audio_sample_rate_ = tts_audio_config.sample_rate;
    tts_audio_channels_ = tts_audio_config.channels;
    tts_audio_format_ = std::move(tts_audio_config.format);
    auto audio_keepalive_config = read_audio_keepalive_config(config_json);
    audio_keepalive_enabled_ = audio_keepalive_config.enabled;
    audio_keepalive_interval_ms_ = audio_keepalive_config.interval_ms;
    audio_keepalive_frame_size_ =
        static_cast<size_t>(audio_keepalive_config.frame_samples);
    sample_conver_rate =
        static_cast<float>(tts_audio_sample_rate_) / kInternalPcmSampleRate;
    LOG(INFO) << "内部音频格式固定为 " << kInternalPcmSampleRate
              << "Hz/" << kInternalPcmChannels
              << "ch/pcm_s16le，后端 TTS 按配置解释为 "
              << tts_audio_sample_rate_ << "Hz/" << tts_audio_channels_
              << "ch/" << tts_audio_format_;

    VoiceDialogSessionOptions vopts;
    vopts.on_tts_audio =
        [this](std::vector<uint8_t> ttsdata) { Tts_Callback(ttsdata); };
    vopts.on_user_speech_end =
        [this, cr = std::move(options.custom_reply)](
            const std::string &user_query) {
            bool has_custom_reply = Custom_Reply(user_query);
            if (cr)
                has_custom_reply |= cr(user_query, session);
            if (has_custom_reply) {
                session->notify_drop_current_tts_sentence();
                ClearSpeakerBuf();
            }
        };
    vopts.on_model_response =
        [this, rc = std::move(options.response_cb)](
            const std::string &modelresponse) {
            ResponseCb(modelresponse);
            if (rc)
                rc(modelresponse);
        };
    vopts.hello_text = std::move(options.hello);
    vopts.mcp_tools = load_mcp_tools_from_config(config_json);
    vopts.mcp_tools.insert(vopts.mcp_tools.end(),
                           std::make_move_iterator(options.mcp_tools.begin()),
                           std::make_move_iterator(options.mcp_tools.end()));

    session = factory->create(config_json, std::move(vopts));
    session->begin_backend_connection();
    session->begin_conversation(session_json,
                                [this]() { ClearSpeakerBuf(); });
    StartAudioKeepalive();
    std::thread([this]() {
        while (true) {
            std::vector<AudioDeviceFrameType> buffer;
            {
                std::unique_lock<std::mutex> lock(queue_mtx_);
                queue_cv_.wait(lock, [this] { return !play_queue_.empty(); });
                buffer = std::move(play_queue_.front());
                play_queue_.pop();
            }
            audio_device_.waitPlayingConsumption();
            audio_device_.write(buffer.data(), buffer.size());
        }
    }).detach();
}

VoiceDialog::VoiceDialog(std::string config_file, std::string session_file,
                         VoiceDialogOptions options)
    : config_file_path(std::move(config_file))
    , session_file_path(std::move(session_file))
    , config_json(load_json_file(config_file_path))
    , session_json(load_json_file(session_file_path))
    , audio_device_(kInternalPcmSampleRate, kInternalFrameSize, -1, true,
                    [this](bool isSpeech, AudioDeviceFrameType *micro,
                           size_t frameSize) {
                        Micro_upload(isSpeech, micro, frameSize);
                    },
                    read_wake_word_config(config_json),
                    [this](std::string keyword) {
                        if (session)
                            session->notify_wake_word_detected(
                                std::move(keyword));
                    },
                    read_audio_device_config(config_json))
    , save_result(options.save_result)
{
    annotate_config_dir(config_json, config_file_path);

    std::string backend_id = "doubao";
    if (config_json.is_object()) {
        auto const &root = config_json.as_object();
        if (auto *v = root.if_contains("voice_provider")) {
            if (v->is_string())
                backend_id = boost::json::value_to<std::string>(*v);
        }
    }

    auto *factory = VoiceDialogBackendRegistry::instance().find(backend_id);
    if (!factory) {
        LOG(ERROR) << "未注册的 voice_provider: " << backend_id
                   << "（请在 VoiceDialogBackendRegistry 注册对应工厂）";
        throw std::runtime_error("unknown voice_provider: " + backend_id);
    }

    if (save_result) {
        SF_INFO sfinfo;
        sfinfo.samplerate = kInternalPcmSampleRate;
        sfinfo.channels = kInternalPcmChannels;
        sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        sfinfo.frames = 0;
        output_sndfile = sf_open("wavs/result.wav", SFM_WRITE, &sfinfo);
        if (!output_sndfile) {
            LOG(ERROR) << "无法创建wav文件" << std::endl;
        }
    }
    tts_frame_buf_ = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[kInternalFrameSize]);
    auto tts_audio_config = read_tts_audio_config(session_json);
    tts_audio_sample_rate_ = tts_audio_config.sample_rate;
    tts_audio_channels_ = tts_audio_config.channels;
    tts_audio_format_ = std::move(tts_audio_config.format);
    auto audio_keepalive_config = read_audio_keepalive_config(config_json);
    audio_keepalive_enabled_ = audio_keepalive_config.enabled;
    audio_keepalive_interval_ms_ = audio_keepalive_config.interval_ms;
    audio_keepalive_frame_size_ =
        static_cast<size_t>(audio_keepalive_config.frame_samples);
    sample_conver_rate =
        static_cast<float>(tts_audio_sample_rate_) / kInternalPcmSampleRate;
    LOG(INFO) << "内部音频格式固定为 " << kInternalPcmSampleRate
              << "Hz/" << kInternalPcmChannels
              << "ch/pcm_s16le，后端 TTS 按配置解释为 "
              << tts_audio_sample_rate_ << "Hz/" << tts_audio_channels_
              << "ch/" << tts_audio_format_;

    VoiceDialogSessionOptions vopts;
    vopts.on_tts_audio =
        [this](std::vector<uint8_t> ttsdata) { Tts_Callback(ttsdata); };
    vopts.on_user_speech_end =
        [this, cr = std::move(options.custom_reply)](
            const std::string &user_query) {
            bool has_custom_reply = Custom_Reply(user_query);
            if (cr)
                has_custom_reply |= cr(user_query, session);
            if (has_custom_reply) {
                session->notify_drop_current_tts_sentence();
                ClearSpeakerBuf();
            }
        };
    vopts.on_model_response =
        [this, rc = std::move(options.response_cb)](
            const std::string &modelresponse) {
            ResponseCb(modelresponse);
            if (rc)
                rc(modelresponse);
        };
    vopts.hello_text = std::move(options.hello);
    vopts.mcp_tools = load_mcp_tools_from_config(config_json);
    vopts.mcp_tools.insert(vopts.mcp_tools.end(),
                           std::make_move_iterator(options.mcp_tools.begin()),
                           std::make_move_iterator(options.mcp_tools.end()));

    session = factory->create(config_json, std::move(vopts));
    session->begin_backend_connection();
    session->begin_conversation(session_json,
                                [this]() { ClearSpeakerBuf(); });
    StartAudioKeepalive();
    std::thread([this]() {
        while (true) {
            std::vector<AudioDeviceFrameType> buffer;
            {
                std::unique_lock<std::mutex> lock(queue_mtx_);
                queue_cv_.wait(lock, [this] { return !play_queue_.empty(); });
                buffer = std::move(play_queue_.front());
                play_queue_.pop();
            }
            audio_device_.waitPlayingConsumption();
            audio_device_.write(buffer.data(), buffer.size());
        }
    }).detach();
}

bool VoiceDialog::Custom_Reply(const std::string &userquery)
{
    (void)userquery;
    return false;
}

void VoiceDialog::ResponseCb(const std::string &modelresponse)
{
    (void)modelresponse;
}

void VoiceDialog::Tts_Callback(std::vector<uint8_t> const &ttsdata)
{
    if (ttsdata.empty())
        return;

    constexpr size_t sample_bytes = sizeof(AudioDeviceFrameType);
    size_t frame_bytes = sample_bytes * tts_audio_channels_;
    size_t aligned_bytes = ttsdata.size() - (ttsdata.size() % frame_bytes);
    if (aligned_bytes == 0) {
        LOG(WARNING) << "丢弃长度非法的 TTS 音频包: " << ttsdata.size()
                     << " bytes";
        return;
    }

    std::vector<uint8_t> trimmed;
    auto const *source = &ttsdata;
    if (aligned_bytes != ttsdata.size()) {
        LOG(WARNING) << "TTS 音频包长度不是 PCM16 帧对齐，丢弃尾部 "
                     << (ttsdata.size() - aligned_bytes) << " bytes";
        trimmed.assign(ttsdata.begin(), ttsdata.begin() + aligned_bytes);
        source = &trimmed;
    }

    std::vector<uint8_t> tts_16k;
    if (tts_audio_sample_rate_ == kInternalPcmSampleRate) {
        tts_16k = *source;
    } else {
        tts_16k = downsample(sample_conver_rate, *source);
    }

    if (tts_16k.empty())
        return;
    if (tts_16k.size() % sample_bytes != 0)
        tts_16k.resize(tts_16k.size() - (tts_16k.size() % sample_bytes));

    std::vector<AudioDeviceFrameType> buffer;
    buffer.resize(tts_16k.size() / sample_bytes);
    memcpy(buffer.data(), tts_16k.data(), tts_16k.size());
    {
        std::lock_guard<std::mutex> lock(queue_mtx_);
        play_queue_.push(std::move(buffer));
    }
    queue_cv_.notify_one();
}

void VoiceDialog::Micro_upload(bool isSpeech, AudioDeviceFrameType *micro,
                               size_t frameSize)
{
    static const int delayframes = 50;
    static int not_speech_cnt = 0;
    if (session == nullptr)
        return;
    if (isSpeech) {
        if (not_speech_cnt > 0)
            not_speech_cnt -= 2;
    } else {
        if (not_speech_cnt < delayframes)
            not_speech_cnt++;
    }
    if (not_speech_cnt < delayframes) {
        if (save_result) {
            sf_write_short(output_sndfile, micro, frameSize);
        }
        session->send_microphone_frame(micro, frameSize);
        NotifyAudioUploaded();
    }
}

void VoiceDialog::StartAudioKeepalive()
{
    if (!audio_keepalive_enabled_ || audio_keepalive_interval_ms_ <= 0 ||
        audio_keepalive_thread_.joinable()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(audio_keepalive_mtx_);
        last_audio_upload_at_ = std::chrono::steady_clock::now();
    }
    audio_keepalive_stop_.store(false);
    audio_keepalive_thread_ =
        std::thread([this]() { AudioKeepaliveLoop(); });
}

void VoiceDialog::StopAudioKeepalive()
{
    audio_keepalive_stop_.store(true);
    audio_keepalive_cv_.notify_all();
    if (audio_keepalive_thread_.joinable()) {
        audio_keepalive_thread_.join();
    }
}

void VoiceDialog::NotifyAudioUploaded()
{
    if (!audio_keepalive_enabled_)
        return;

    {
        std::lock_guard<std::mutex> lock(audio_keepalive_mtx_);
        last_audio_upload_at_ = std::chrono::steady_clock::now();
    }
    audio_keepalive_cv_.notify_all();
}

void VoiceDialog::AudioKeepaliveLoop()
{
    using Clock = std::chrono::steady_clock;
    auto const interval =
        std::chrono::milliseconds(audio_keepalive_interval_ms_);
    std::vector<AudioDeviceFrameType> silence(audio_keepalive_frame_size_, 0);

    std::unique_lock<std::mutex> lock(audio_keepalive_mtx_);
    while (!audio_keepalive_stop_.load()) {
        auto const observed_last_upload = last_audio_upload_at_;
        auto const due = observed_last_upload + interval;
        bool woke_for_state_change = audio_keepalive_cv_.wait_until(
            lock, due, [this, observed_last_upload]() {
                return audio_keepalive_stop_.load() ||
                       last_audio_upload_at_ != observed_last_upload;
            });
        if (audio_keepalive_stop_.load()) {
            break;
        }
        if (woke_for_state_change) {
            continue;
        }

        lock.unlock();
        if (session && !silence.empty()) {
            session->send_microphone_frame(silence.data(), silence.size());
        }
        lock.lock();
        last_audio_upload_at_ = Clock::now();
    }
}

void VoiceDialog::ClearSpeakerBuf()
{
    {
        std::lock_guard<std::mutex> lock(queue_mtx_);
        std::queue<std::vector<AudioDeviceFrameType>> empty;
        std::swap(play_queue_, empty);
    }
}

void VoiceDialog::Run()
{
    session->run();
}

void VoiceDialog::Stop()
{
    StopAudioKeepalive();
    session->end_conversation();
    session->end_backend_connection();
    session->stop();
}

VoiceDialog::~VoiceDialog()
{
    if (!session)
        return;
    StopAudioKeepalive();
    session->end_conversation();
    session->end_backend_connection();
}

} // namespace konodoki::voice_dialog
