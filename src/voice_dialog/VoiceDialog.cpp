#include "voice_dialog/VoiceDialog.hpp"

#include "audio_resample.hpp"
#include "boost/json/serialize.hpp"
#include "voice_dialog/IVoiceDialogSessionFactory.hpp"
#include "voice_dialog/mcp/McpPluginLoader.hpp"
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

#define SampleRate 16000
#define FrameSize 320

namespace
{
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

int read_tts_sample_rate(boost::json::value const &session_config)
{
    if (session_config.is_object()) {
        auto const &root = session_config.as_object();
        if (auto *tts = root.if_contains("tts"); tts && tts->is_object()) {
            auto const &tts_obj = tts->as_object();
            if (auto *audio = tts_obj.if_contains("audio_config");
                audio && audio->is_object()) {
                auto const &audio_obj = audio->as_object();
                if (auto *sample_rate = audio_obj.if_contains("sample_rate");
                    sample_rate && sample_rate->is_int64()) {
                    return static_cast<int>(sample_rate->as_int64());
                }
            }
        }
    }
    return SampleRate;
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
    , audio_device_(SampleRate, FrameSize, -1, true,
                    [this](bool isSpeech, AudioDeviceFrameType *micro,
                           size_t frameSize) {
                        Micro_upload(isSpeech, micro, frameSize);
                    },
                    read_wake_word_config(config_json))
    , save_result(options.save_result)
{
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
        sfinfo.samplerate = SampleRate;
        sfinfo.channels = 1;
        sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        sfinfo.frames = 0;
        output_sndfile = sf_open("wavs/result.wav", SFM_WRITE, &sfinfo);
        if (!output_sndfile) {
            LOG(ERROR) << "无法创建wav文件" << std::endl;
        }
    }
    tts_frame_buf_ = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[FrameSize]);
    sample_conver_rate =
        static_cast<float>(read_tts_sample_rate(session_json)) / SampleRate;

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
    , audio_device_(SampleRate, FrameSize, -1, true,
                    [this](bool isSpeech, AudioDeviceFrameType *micro,
                           size_t frameSize) {
                        Micro_upload(isSpeech, micro, frameSize);
                    },
                    read_wake_word_config(config_json))
    , save_result(options.save_result)
{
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
        sfinfo.samplerate = SampleRate;
        sfinfo.channels = 1;
        sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        sfinfo.frames = 0;
        output_sndfile = sf_open("wavs/result.wav", SFM_WRITE, &sfinfo);
        if (!output_sndfile) {
            LOG(ERROR) << "无法创建wav文件" << std::endl;
        }
    }
    tts_frame_buf_ = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[FrameSize]);
    sample_conver_rate =
        static_cast<float>(read_tts_sample_rate(session_json)) / SampleRate;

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

void VoiceDialog::Tts_Callback(std::vector<uint8_t> &ttsdata)
{
    std::vector<uint8_t> tts_16k = downsample(sample_conver_rate, ttsdata);
    std::vector<AudioDeviceFrameType> buffer;
    buffer.resize(tts_16k.size() / 2);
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
    session->end_conversation();
    session->end_backend_connection();
    session->stop();
}

VoiceDialog::~VoiceDialog()
{
    if (!session)
        return;
    session->end_conversation();
    session->end_backend_connection();
}

} // namespace konodoki::voice_dialog
