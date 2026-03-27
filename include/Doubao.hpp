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
#include <boost/beast.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/asio.hpp>
#include <boost/uuid/uuid.hpp> // uuid 类
#include <boost/uuid/uuid_generators.hpp> // 包含 random_generator
#include <boost/uuid/uuid_io.hpp> // 包含 to_string
#include <AudioDevice.hpp>
#include <unordered_map>
#include <vector>
#include <functional>
#include <ng-log/logging.h>
#include <queue>
#include <mutex>
#include <condition_variable>
#include "mrbuffer.hpp"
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
static std::vector<uint8_t> downsample(float ratio,
                                       const std::vector<uint8_t> &ttsdata)
{
    if (ttsdata.empty())
        return {};

    const int16_t *src = reinterpret_cast<const int16_t *>(ttsdata.data());
    size_t src_samples = ttsdata.size() / sizeof(int16_t);
    size_t dst_samples = static_cast<size_t>(src_samples / ratio);

    std::vector<uint8_t> result(dst_samples * sizeof(int16_t));
    int16_t *dst = reinterpret_cast<int16_t *>(result.data());

    const uint32_t ratio_fixed = static_cast<uint32_t>(ratio * 65536.0f);
    uint32_t pos_fixed = 0;

    size_t i = 0;
    // 每次处理 4 个采样点，以确保 32 位乘法的安全
    for (; i + 3 < dst_samples; i += 4) {
        uint32_t p0 = pos_fixed;
        uint32_t p1 = p0 + ratio_fixed;
        uint32_t p2 = p1 + ratio_fixed;
        uint32_t p3 = p2 + ratio_fixed;
        pos_fixed = p3 + ratio_fixed;

        // 获取 y0 和 y1
        // (注意：需确保不越界，此处简化逻辑，实际建议预留少量末尾缓冲区)
        int32_t y0_0 = src[p0 >> 16], y1_0 = src[(p0 >> 16) + 1];
        int32_t y0_1 = src[p1 >> 16], y1_1 = src[(p1 >> 16) + 1];
        int32_t y0_2 = src[p2 >> 16], y1_2 = src[(p2 >> 16) + 1];
        int32_t y0_3 = src[p3 >> 16], y1_3 = src[(p3 >> 16) + 1];

        // 1. 装载到 SSE 寄存器 (__m128i 是 128 位，存放 4 个 32 位整数)
        __m128i v_y0 = _mm_setr_epi32(y0_0, y0_1, y0_2, y0_3);
        __m128i v_y1 = _mm_setr_epi32(y1_0, y1_1, y1_2, y1_3);
        __m128i v_frac =
            _mm_setr_epi32(p0 & 0xFFFF, p1 & 0xFFFF, p2 & 0xFFFF, p3 & 0xFFFF);

        // 2. 计算 (y1 - y0)
        __m128i v_diff = _mm_sub_epi32(v_y1, v_y0);

        // 3. 计算 (y1 - y0) * frac
        // SSE2 下没有直接的 epi32 乘法，这里使用兼容性最好的实现方式
        // 或者如果你确定编译环境支持 SSE4.1，请开启编译参数 -msse4.1
        __m128i v_mul = _mm_mullo_epi16(v_diff, v_frac); // 这行在 diff < 32767
                                                         // 时有效

        // 更通用的 32位乘法实现 (手动模拟 _mm_mullo_epi32):
        __m128i tmp1 = _mm_mul_epu32(v_diff, v_frac);
        __m128i tmp2 =
            _mm_mul_epu32(_mm_srli_si128(v_diff, 4), _mm_srli_si128(v_frac, 4));
        v_mul = _mm_unpacklo_epi32(
            _mm_shuffle_epi32(tmp1, _MM_SHUFFLE(0, 0, 2, 0)),
            _mm_shuffle_epi32(tmp2, _MM_SHUFFLE(0, 0, 2, 0)));

        // 4. 最终计算: y0 + (v_mul >> 16)
        __m128i v_res = _mm_add_epi32(v_y0, _mm_srai_epi32(v_mul, 16));

        // 5. 压缩回 16 位并存储
        // _mm_packs_epi32 会进行饱和处理，防止音频爆音
        __m128i v_packed = _mm_packs_epi32(v_res, v_res);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(&dst[i]), v_packed);
    }

    // 处理余数... (同上一个版本的 Scalar fallback)
    for (; i < dst_samples; ++i) {
        uint32_t idx = pos_fixed >> 16;
        if (idx + 1 < src_samples) {
            int32_t y0 = src[idx];
            dst[i] = static_cast<int16_t>(
                y0 +
                (((src[idx + 1] - y0) * (int32_t)(pos_fixed & 0xFFFF)) >> 16));
        } else {
            dst[i] = src[idx];
        }
        pos_fixed += ratio_fixed;
    }

    return result;
}
namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = net::ssl;
using tcp = net::ip::tcp;
static const std::unordered_map<int, std::string> DOUBAO_EVENT_MAP = {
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
using DoubaoSessionTTSCb = std::function<void(const std::vector<uint8_t> &)>;
//返回值为是否拦截模型自身的输出内容
using DoubaoSessionCustomReply = std::function<void(const std::string &)>;
using DoubaoSessionResponseCb = std::function<void(const std::string &)>;
class DoubaoSession {
private:
    net::io_context ioc_;
    ssl::context ctx_;
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> ws_;
    beast::flat_buffer buffer_;
    //业务逻辑分发线程池
    net::thread_pool thread_pool_{ 4 };
    net::strand<net::thread_pool::executor_type> strand_{ net::make_strand(
        thread_pool_) };
    void ReadLoop();
    void HandlePacket(const DoubaoBinaryPacket &p);
    DoubaoBinaryPacket solvePacket(boost::beast::flat_buffer &data);
    std::string session_id;
    bool session_started_;
    std::string dialog_id;
    DoubaoSessionTTSCb tts_cb_;
    DoubaoSessionCustomReply custom_reply_;
    DoubaoSessionResponseCb response_cb_;
    std::stringstream ASR_stream_;
    std::stringstream ChatResponse_stream_;
    int64_t in_text_token_sum, in_audio_token_sum, out_text_token_sum,
        out_audio_token_sum, cached_text_token_sum;
    std::function<void(void)> interrup_speaker_fuc_;
    //等待的tts句子数，有时候用户自定义回复的时候，有可能已经有一个句子生成了，这时候要清空播放队列的同时等待下一个句子
    int sentence_wait_ = 0;
    std::string hello_text_;

public:
    DoubaoSession(boost::json::value &config_jv,
                  DoubaoSessionTTSCb tts_cb = nullptr,
                  DoubaoSessionCustomReply custom_reply = nullptr,
                  DoubaoSessionResponseCb response_cb = nullptr,std::string hello="");
    void run();
    void stop();
    std::string getUsage();
    void StartConnection();
    void FinishConnection();
    void StartSession(boost::json::value &session_jv,
                      std::function<void(void)> interrup_speaker_fuc);
    void FinishSession();
    void SayHello(std::string hello);
    void TaskRequest(int16_t *data, size_t size);
    void ChatTTSText(bool start, bool end, std::string str);
    void ChatTextQuery(std::string str);
    void ChatRAGText(std::string str);
    void LostOneSentence();
};
/* -------------------------------------------------------------------------- */
/*                                    豆包主类 */
/* -------------------------------------------------------------------------- */
using DoubaoCustomReply =
    std::function<bool(const std::string &, std::shared_ptr<DoubaoSession>)>;
class Doubao {
private:
    std::string config_file_path;
    std::string session_file_path;
    //配置
    boost::json::value config_json;
    boost::json::value session_json;
    std::shared_ptr<AudioDeviceFrameType[]> tts_frame_buf_;
    AudioDevice audio_device_;
    float sample_conver_rate; //服务器与本地samplerate转换
    //音频缓存队列
    std::queue<std::vector<AudioDeviceFrameType>> play_queue_;
    std::mutex queue_mtx_;
    std::condition_variable queue_cv_;
    //返回值为是否拦截模型自身的输出内容
    bool Custom_Reply(const std::string &user_query);
    void Tts_Callback(std::vector<uint8_t> &ttsdata);
    void ResponseCb(const std::string &modelResponse);
    void Micro_upload(bool isSpeech, AudioDeviceFrameType *micro,
                      size_t frameSize);
    void ClearSpeakerBuf();
    SNDFILE *output_sndfile;
    bool save_result;

public:
    std::shared_ptr<DoubaoSession> sesson;
    explicit Doubao(std::string config_file, std::string session_file, bool save_result=false,
                    DoubaoCustomReply custom_reply_ = nullptr,
                    DoubaoSessionResponseCb response_cb_ = nullptr,std::string hello="");
    void Run();
    void Stop();
    ~Doubao();
};
}
#endif