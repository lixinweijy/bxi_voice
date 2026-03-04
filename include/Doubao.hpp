/*** 
 * @                       _oo0oo_
 * @                      o8888888o
 * @                      88" . "88
 * @                      (| -_- |)
 * @                      0\  =  /0
 * @                    ___/`---'\___
 * @                  .' \\|     |// '.
 * @                 / \\|||  :  |||// \
 * @                / _||||| -:- |||||- \
 * @               |   | \\\  - /// |   |
 * @               | \_|  ''\---/''  |_/ |
 * @               \  .-\__  '-'  ___/-. /
 * @             ___'. .'  /--.--\  `. .'___
 * @          ."" '<  `.___\_<|>_/___.' >' "".
 * @         | | :  `- \`.;`\ _ /`;.`/ - ` : | |
 * @         \  \ `_.   \_ __\ /__ _/   .-` /  /
 * @     =====`-.____`.___ \_____/___.-`___.-'=====
 * @                       `=---='
 * @
 * @
 * @     ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
 * @
 * @           佛祖保佑     永不宕机     永无BUG
 * @
 * @       佛曰:  
 * @               写字楼里写字间，写字间里程序员；  
 * @               程序人员写程序，又拿程序换酒钱。  
 * @               酒醒只在网上坐，酒醉还来网下眠；  
 * @               酒醉酒醒日复日，网上网下年复年。  
 * @               但愿老死电脑间，不愿鞠躬老板前；  
 * @               奔驰宝马贵者趣，公交自行程序员。  
 * @               别人笑我忒疯癫，我笑自己命太贱；  
 * @               不见满街漂亮妹，哪个归得程序员？
 */

/***
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-03 12:28:06
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-03 12:29:23
 * @FilePath: /awsome_doubao2/include/Doubao.h
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#ifndef DOUBAO_HEADER
#define DOUBAO_HEADER
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iomanip>
#include <memory>
#include <sndfile.h>
#include <sstream>
#include <string>
#include "boost/json.hpp"
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/uuid/uuid.hpp> // uuid 类
#include <boost/uuid/uuid_generators.hpp> // 包含 random_generator
#include <boost/uuid/uuid_io.hpp> // 包含 to_string
#include <boost/circular_buffer.hpp>
#include <AudioDevice.h>
#include <unordered_map>
#include <vector>
#include <functional>
#include <ng-log/logging.h>
#include <queue>
#include <mutex>
#include <condition_variable>
namespace konodoki
{
/* -------------------------------------------------------------------------- */
/*                                    会话管理 */
/* -------------------------------------------------------------------------- */
static std::string bytesToHex(const std::vector<uint8_t> &bytes,
                              int max_len = -1)
{
    if (bytes.empty())
        return "None";
    std::stringstream ss;
    int cnt = 0;
    for (auto b : bytes) {
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)b << " ";
        if (cnt++ > max_len && max_len != -1) {
            break;
        }
    }
    return ss.str();
}
static std::string bufferToHex(boost::beast::flat_buffer const &buffer)
{
    std::stringstream ss;
    ss << std::hex << std::setfill('0');
    std::string data = boost::beast::buffers_to_string(buffer.data());
    for (unsigned char c : data) {
        ss << std::setw(2) << static_cast<int>(c) << " ";
    }
    return ss.str();
}
/**
 * 将 24k 16bit 单声道 PCM 降采样为 16k
 * @param ttsdata 输入数据 (24000Hz, 16bit, Little Endian)
 * @return 降采样后的数据 (16000Hz)
 */
static std::vector<uint8_t> downsample(float ratio,
                                       const std::vector<uint8_t> &ttsdata)
{
    // 1. 将字节流转为 16bit 样本 (2 字节为一个 sample)
    const int16_t *input = reinterpret_cast<const int16_t *>(ttsdata.data());
    size_t input_samples_count = ttsdata.size() / sizeof(int16_t);

    size_t output_samples_count =
        static_cast<size_t>(input_samples_count / ratio);

    std::vector<int16_t> output_samples;
    output_samples.reserve(output_samples_count);

    for (size_t i = 0; i < output_samples_count; ++i) {
        // 计算在原采样序列中的位置
        double pos = i * ratio;
        size_t index_low = static_cast<size_t>(pos);
        size_t index_high = index_low + 1;

        if (index_high >= input_samples_count) {
            output_samples.push_back(input[index_low]);
            continue;
        }

        // 线性插值计算: y = y0 + (y1 - y0) * fraction
        double fraction = pos - index_low;
        int16_t interpolated_sample = static_cast<int16_t>(
            input[index_low] +
            (input[index_high] - input[index_low]) * fraction);

        output_samples.push_back(interpolated_sample);
    }

    // 2. 将 16bit 样本转回字节流 (uint8_t)
    std::vector<uint8_t> result(output_samples.size() * sizeof(int16_t));
    std::memcpy(result.data(), output_samples.data(), result.size());

    return result;
}
namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = net::ssl;
using tcp = net::ip::tcp;
const std::unordered_map<int, std::string> DOUBAO_EVENT_MAP = {
    // --- 客户端请求事件 (Request) ---
    { 1, "开始连接 (StartConnection)" },
    { 2, "结束连接 (FinishConnection)" },
    { 100, "开始会话 (StartSession)" },
    { 102, "结束会话 (FinishSession)" },
    { 200, "上传音频 (TaskRequest)" },
    { 201, "更新配置 (UpdateConfig)" },
    { 300, "打招呼 (SayHello)" },
    { 400, "音频输入结束 (EndASR)" },
    { 500, "文本转语音 (ChatTTSText)" },
    { 501, "文本查询 (ChatTextQuery)" },
    { 502, "外部RAG输入 (ChatRAGText)" },
    { 510, "创建上下文 (ConversationCreate)" },
    { 511, "更新上下文 (ConversationUpdate)" },
    { 512, "查询上下文 (ConversationRetrieve)" },
    { 513, "截断上下文 (ConversationTruncate)" },
    { 514, "删除上下文 (ConversationDelete)" },
    { 515, "客户端打断 (ClientInterrupt)" },

    // --- 服务端响应事件 (Response/Ack) ---
    { 50, "连接已建立 (ConnectionStarted)" },
    { 51, "连接失败 (ConnectionFailed)" },
    { 52, "连接结束 (ConnectionFinished)" },
    { 150, "会话已启动 (SessionStarted)" },
    { 152, "会话已结束 (SessionFinished)" },
    { 153, "会话失败 (SessionFailed)" },
    { 154, "用量信息 (UsageResponse)" },
    { 251, "配置更新确认 (ConfigUpdated)" },
    { 350, "语音合成起始 (TTSSentenceStart)" },
    { 351, "语音分句结束 (TTSSentenceEnd)" },
    { 352, "语音音频数据 (TTSResponse)" },
    { 359, "语音合成结束 (TTSEnded)" },
    { 450, "识别首字返回 (ASRInfo)" },
    { 451, "识别文本结果 (ASRResponse)" },
    { 459, "识别结束 (ASREnded)" },
    { 550, "模型文本回复 (ChatResponse)" },
    { 553, "文本查询确认 (ChatTextQueryConfirmed)" },
    { 559, "文本回复结束 (ChatEnded)" },
    { 567, "上下文创建确认 (ConversationCreated)" },
    { 568, "上下文更新确认 (ConversationUpdated)" },
    { 569, "上下文查询确认 (ConversationRetrieved)" },
    { 570, "上下文截断确认 (ConversationTruncated)" },
    { 571, "上下文删除确认 (ConversationDeleted)" },
    { 599, "通用错误描述 (DialogCommonError)" }
};
struct DoubaoBinaryPacket_Header {
    int8_t ProtocolVersion; // 4 bits
    int8_t HeaderSize; // 4 bits (通常固定为 1)
    int8_t MessageType; // 4 bits
    int8_t MessageTypeSpecificFlags; // 4 bits 额外信息flag
    int8_t SerializationMethod; // 4 bits 序列化方式 0:二进制 1:JSON
    int8_t CompressionMethod; // 4 bits 压缩方式 0:无 1:gzip
    int8_t Reserved; // 8 bits

    // 格式化为易读的详细描述字符串
    std::string toString() const
    {
        std::stringstream ss;
        ss << "[DoubaoHeader] "
           << std::endl
           //    << "RawHex: " << toHex() << " | "
           << "Ver: " << (int)ProtocolVersion << ", "
           << "HeaderSize: " << (int)HeaderSize << ", "
           << "Type: " << (int)MessageType << ", "
           << "SpecificFlags: " << (int)MessageTypeSpecificFlags << ", "
           << "Serial: " << (SerializationMethod == 1 ? "JSON" : "Binary")
           << ", "
           << "Compress: " << (CompressionMethod == 1 ? "Gzip" : "None");
        return ss.str();
    }

    // 格式化为紧凑的 16 进制字符串 (例如: "11 12 11 00")
    std::string toHex() const
    {
        auto bytes = toBinary();
        std::stringstream ss;
        for (auto b : bytes) {
            ss << std::hex << std::setw(2) << std::setfill('0') << (int)b
               << " ";
        }
        std::string res = ss.str();
        if (!res.empty())
            res.pop_back(); // 去掉最后一个空格
        return res;
    }

    // 将结构体编码为可以直接发送的 4 字节二进制数组
    std::vector<uint8_t> toBinary() const
    {
        std::vector<uint8_t> data(4);
        // Byte 0: [Version(4bit)][Size(4bit)]
        data[0] =
            static_cast<uint8_t>((ProtocolVersion << 4) | (HeaderSize & 0x0F));
        // Byte 1: [Type(4bit)][Flags(4bit)]
        data[1] = static_cast<uint8_t>((static_cast<int8_t>(MessageType) << 4) |
                                       (MessageTypeSpecificFlags & 0x0F));
        // Byte 2: [Serial(4bit)][Compress(4bit)]
        data[2] = static_cast<uint8_t>((SerializationMethod << 4) |
                                       (CompressionMethod & 0x0F));
        // Byte 3: Reserved
        data[3] = static_cast<uint8_t>(Reserved);
        return data;
    }
};
struct DoubaoBinaryPacket_Option {
    int32_t code; // 4字节: 错误码
    int32_t sequence; // 4字节: 事件序号
    int32_t event; // 4字节: 预定义事件ID

    // 变长字段 1: Connect ID
    uint32_t connect_id_size; // 4字节: 长度
    std::vector<uint8_t> connect_id;

    // 变长字段 2: Session ID
    uint32_t session_id_size; // 4字节: 长度
    std::vector<uint8_t> session_id;

    // 1. 序列化：将 Option 部分打包为二进制流
    std::vector<uint8_t> toBinary(int8_t MessageTypeSpecificFlags) const
    {
        std::vector<uint8_t> data;

        // 辅助 Lambda：将 32 位整数以大端序压入 vector
        auto push_be32 = [&](int32_t val) {
            uint32_t be =
                boost::endian::native_to_big(static_cast<uint32_t>(val));
            const uint8_t *p = reinterpret_cast<const uint8_t *>(&be);
            data.insert(data.end(), p, p + 4);
        };
        if (MessageTypeSpecificFlags == 0x0F) { // 15: Error
            push_be32(code);
        } else if (MessageTypeSpecificFlags >= 0x01 &&
                   MessageTypeSpecificFlags <= 0x03) { // Sequence 相关
            push_be32(sequence);
        } else if (MessageTypeSpecificFlags == 0x04) { // 4: Event
            push_be32(event);
        }

        if (connect_id_size > 0) {
            // 处理 Connect ID (注意：只有 Connect 事件才携带，如果为空则 size
            // 为 0)
            push_be32(static_cast<uint32_t>(connect_id.size()));
            data.insert(data.end(), connect_id.begin(), connect_id.end());

        } else if (session_id_size > 0) {
            // 处理 Session ID
            push_be32(static_cast<uint32_t>(session_id.size()));
            data.insert(data.end(), session_id.begin(), session_id.end());
        }

        return data;
    }
    // 格式化为紧凑的 16 进制字符串 (例如: "11 12 11 00")
    std::string toHex(int8_t MessageTypeSpecificFlags) const
    {
        auto bytes = toBinary(MessageTypeSpecificFlags);
        std::stringstream ss;
        for (auto b : bytes) {
            ss << std::hex << std::setw(2) << std::setfill('0') << (int)b
               << " ";
        }
        std::string res = ss.str();
        if (!res.empty())
            res.pop_back(); // 去掉最后一个空格
        return res;
    }
    std::string toString() const
    {
        std::stringstream ss;
        ss << "[Option] " << std::endl
           << "Code: " << code << ", "
           << "Seq: " << sequence << ", "
           << "Event: " << event << "\n"
           << "ConnectID(" << connect_id.size()
           << "): " << bytesToHex(connect_id) << "\n"
           << "SessionID(" << session_id.size()
           << "): " << bytesToHex(session_id);
        return ss.str();
    }
};
struct DoubaoBinaryPacket {
    DoubaoBinaryPacket_Header header;
    DoubaoBinaryPacket_Option option;
    uint32_t payload_size;
    std::vector<uint8_t> payload;
    // 格式化为紧凑的 16 进制字符串 (例如: "11 12 11 00")
    std::string toHex() const
    {
        auto bytes = toBinary();
        std::stringstream ss;
        for (auto b : bytes) {
            ss << std::hex << std::setw(2) << std::setfill('0') << (int)b
               << " ";
        }
        std::string res = ss.str();
        if (!res.empty())
            res.pop_back(); // 去掉最后一个空格
        return res;
    }
    // 将整个数据包（Header + Option + PayloadSize + Payload）打包成二进制流
    std::vector<uint8_t> toBinary() const
    {
        std::vector<uint8_t> full_packet;

        // 1. 压入 Header (4字节)
        std::vector<uint8_t> header_bin = header.toBinary();
        full_packet.insert(full_packet.end(), header_bin.begin(),
                           header_bin.end());

        // 2. 压入 Option (变长)
        // 注意：这里的 option.toBinary() 已经处理了 code/seq/event 以及变长的
        // ID
        std::vector<uint8_t> option_bin =
            option.toBinary(header.MessageTypeSpecificFlags);
        full_packet.insert(full_packet.end(), option_bin.begin(),
                           option_bin.end());

        // 3. 压入 Payload Size (4字节，大端序)
        uint32_t actual_payload_size = static_cast<uint32_t>(payload.size());
        uint32_t size_be = boost::endian::native_to_big(actual_payload_size);
        const uint8_t *size_ptr = reinterpret_cast<const uint8_t *>(&size_be);
        full_packet.insert(full_packet.end(), size_ptr, size_ptr + 4);

        // 4. 压入 Payload 实际数据
        if (!payload.empty()) {
            full_packet.insert(full_packet.end(), payload.begin(),
                               payload.end());
        }

        return full_packet;
    }
    std::string toString() const
    {
        std::stringstream ss;
        ss << header.toString() << std::endl;
        ss << option.toString() << std::endl;
        ss << "Payload(" << payload_size << ")：" << bytesToHex(payload, 25)
           << std::endl;
        return ss.str();
    }
    // 辅助函数：快速判断是否是错误包
    bool isError() const
    {
        return header.MessageType == 0x0F ||
               header.MessageTypeSpecificFlags == 0x0F;
    }
};
class DoubaoSession {
private:
    net::io_context ioc_;
    ssl::context ctx_;
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> ws_;
    beast::flat_buffer buffer_;
    void ReadLoop();
    void HandlePacket(const DoubaoBinaryPacket &p);
    DoubaoBinaryPacket solvePacket(boost::beast::flat_buffer &data);
    std::string session_id;
    bool session_started_;
    std::string dialog_id;
    using DoubaoSessionTTSCb =
        std::function<void(const std::vector<uint8_t> &)>;
    DoubaoSessionTTSCb tts_cb_;
    std::stringstream ASR_stream_;
    std::stringstream ChatResponse_stream_;
    int64_t in_text_token_sum,in_audio_token_sum,out_text_token_sum,out_audio_token_sum,cached_text_token_sum;
    std::function<void(void)> interrup_speaker_fuc_;
public:
    DoubaoSession(boost::json::value &config_jv, DoubaoSessionTTSCb tts_cb_);
    void run();
    void stop();
    std::string getUsage();
    void StartConnection();
    void FinishConnection();
    void StartSession(boost::json::value &session_jv,std::function<void(void)> interrup_speaker_fuc);
    void FinishSession();
    void SayHello(std::string hello);
    void TaskRequest(int16_t *data,size_t size);
};
/* -------------------------------------------------------------------------- */
/*                              用于自动初始化PortAudio */
/* -------------------------------------------------------------------------- */
class PortAudioGuard {
public:
    PortAudioGuard()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (count_ == 0) {
            Pa_Initialize();
        }
        ++count_;
    }

    ~PortAudioGuard()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        --count_;
        if (count_ == 0) {
            Pa_Terminate();
        }
    }

private:
    static inline int count_ = 0;
    static inline std::mutex mutex_;
};
/* -------------------------------------------------------------------------- */
/*                                    豆包主类 */
/* -------------------------------------------------------------------------- */
class Doubao {
private:
    std::string config_file_path;
    std::string session_file_path;
    //配置
    boost::json::value config_json;
    boost::json::value session_json;
    std::shared_ptr<AudioDeviceFrameType[]> tts_frame_buf_;
    PortAudioGuard audio_guard_; //必须在AudioDevice前面！！！！！！！
    AudioDevice audio_device_;
    float sample_conver_rate;//服务器与本地samplerate转换
    //音频缓存队列
    std::queue<std::vector<AudioDeviceFrameType>> play_queue_;
    std::mutex queue_mtx_;
    std::condition_variable queue_cv_;
    void Tts_Callback(std::vector<uint8_t> &ttsdata);
    void Micro_upload(bool isSpeech, AudioDeviceFrameType *micro,
                      size_t frameSize);
    SNDFILE *output_sndfile;
public:
    std::shared_ptr<DoubaoSession> sesson;
    explicit Doubao(std::string config_file, std::string session_file);
    void Run();
    void Stop();
    ~Doubao();
};
}
#endif