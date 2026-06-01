#include "voice_dialog/backends/doubao/doubao_protocol.hpp"

#include <algorithm>
#include <ng-log/logging.h>

namespace konodoki
{

const std::unordered_map<int, std::string> DOUBAO_EVENT_MAP = {
    { 1, "开始连接" },
    { 2, "结束连接" },
    { 15, "请求错误 (Error)" },
    { 100, "开始会话" },
    { 102, "结束会话" },
    { 200, "上传音频" },
    { 201, "更新配置 (UpdateConfig)" },
    { 300, "打招呼" },
    { 400, "音频输入结束 (EndASR)" },
    { 500, "文本转语音" },
    { 501, "文本查询" },
    { 502, "外部RAG输入" },
    { 510, "创建上下文 (ConversationCreate)" },
    { 511, "更新上下文 (ConversationUpdate)" },
    { 512, "查询上下文 (ConversationRetrieve)" },
    { 513, "截断上下文 (ConversationTruncate)" },
    { 514, "删除上下文 (ConversationDelete)" },
    { 515, "客户端打断 (ClientInterrupt)" },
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
    { 553, "文本查询确认" },
    { 559, "文本回复结束 (ChatEnded)" },
    { 567, "上下文创建确认 (ConversationCreated)" },
    { 568, "上下文更新确认 (ConversationUpdated)" },
    { 569, "上下文查询确认 (ConversationRetrieved)" },
    { 570, "上下文截断确认 (ConversationTruncated)" },
    { 571, "上下文删除确认 (ConversationDeleted)" },
    { 599, "通用错误描述 (DialogCommonError)" }
};

DoubaoBinaryPacket parse_doubao_packet(std::vector<uint8_t> const &data)
{
    DoubaoBinaryPacket packet;
    size_t offset = 0;

    auto remaining = [&]() { return data.size() - offset; };
    auto read_be32 = [&]() {
        uint32_t val = (static_cast<uint32_t>(data[offset]) << 24) |
                       (static_cast<uint32_t>(data[offset + 1]) << 16) |
                       (static_cast<uint32_t>(data[offset + 2]) << 8) |
                       static_cast<uint32_t>(data[offset + 3]);
        offset += 4;
        return val;
    };

    if (remaining() < 4)
        return packet;
    const uint8_t *h_ptr = data.data();
    packet.header.ProtocolVersion = h_ptr[0] >> 4;
    packet.header.HeaderSize = h_ptr[0] & 0x0f;
    packet.header.MessageType = h_ptr[1] >> 4;
    packet.header.MessageTypeSpecificFlags = h_ptr[1] & 0x0f;
    packet.header.SerializationMethod = h_ptr[2] >> 4;
    packet.header.CompressionMethod = h_ptr[2] & 0x0f;
    packet.header.Reserved = h_ptr[3];
    offset += 4;

    if (remaining() >= 4) {
        uint32_t first_val = read_be32();
        uint8_t flags = packet.header.MessageTypeSpecificFlags;

        if (flags == 0x0F) {
            packet.option.sequence = 0;
            packet.option.code = static_cast<int32_t>(first_val);
            packet.option.event = 0;
        } else if (flags >= 0x00 && flags <= 0x03) {
            packet.option.sequence = static_cast<int32_t>(first_val);
            packet.option.code = 0;
            packet.option.event = 0;
        } else if (flags == 0x04) {
            packet.option.sequence = 0;
            packet.option.code = 0;
            packet.option.event = static_cast<int32_t>(first_val);
        }
    }

    if (remaining() >= 4) {
        bool const expects_id =
            packet.option.event == 1 || packet.option.event == 2 ||
            packet.option.event == 50 || packet.option.event == 51 ||
            packet.option.event == 52 || packet.option.event != 0;
        size_t id_size_offset = offset;
        uint32_t id_size = read_be32();
        if (!expects_id) {
            offset = id_size_offset;
        } else if (id_size > 0 && remaining() >= id_size) {
            std::vector<uint8_t> id_data(id_size);
            std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(offset),
                        id_size, id_data.begin());
            offset += id_size;
            if (packet.option.event == 1 || packet.option.event == 2 ||
                packet.option.event == 50 || packet.option.event == 51 ||
                packet.option.event == 52) {
                packet.option.connect_id = std::move(id_data);
            } else if (packet.option.event != 0) {
                packet.option.session_id = std::move(id_data);
            }
        } else {
            LOG(ERROR) << "id长度出错 期待：" << id_size << "  ,实际："
                       << remaining();
            return packet;
        }
    }

    if (remaining() >= 4) {
        uint32_t p_size = read_be32();
        packet.payload_size = p_size;

        if (p_size > 0 && remaining() >= p_size) {
            packet.payload.resize(p_size);
            std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(offset),
                        p_size, packet.payload.begin());
            offset += p_size;
        } else {
            LOG(ERROR) << "Payload长度出错 期待：" << p_size << " ,实际："
                       << remaining();
        }
    } else {
        packet.payload_size = 0;
    }

    return packet;
}

} // namespace konodoki
