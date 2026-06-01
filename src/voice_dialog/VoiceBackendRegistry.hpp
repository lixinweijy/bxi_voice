#pragma once

#include "VoiceBackend.hpp"
#include "VoiceBackendConfig.hpp"
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace konodoki::voice_dialog
{

/**
 * 创建 VoiceBackend。每种云端/API 提供一个工厂实现并注册到 VoiceDialogBackendRegistry。
 *
 * connection_config：由配置加载层生成的只读后端连接配置快照。
 */
class VoiceBackendFactory {
public:
    virtual ~VoiceBackendFactory() = default;

    /** 稳定标识，与配置文件里的 provider 字段对应，例如 "doubao"。 */
    virtual std::string backend_id() const = 0;

    virtual std::shared_ptr<VoiceBackend>
    create(VoiceBackendConnectionConfig const &connection_config,
           VoiceBackendTurnConfig const &turn_config,
           VoiceBackendOptions options) = 0;
};

/** 全局后端注册表（进程级）。默认后端会在首次查询时自动注册。 */
class VoiceDialogBackendRegistry {
public:
    static VoiceDialogBackendRegistry &instance();

    void register_backend(std::unique_ptr<VoiceBackendFactory> factory);

    /** @return nullptr 若未注册 */
    VoiceBackendFactory *find(std::string const &backend_id) const;

private:
    VoiceDialogBackendRegistry() = default;

    mutable std::mutex mu_;
    std::unordered_map<std::string, std::unique_ptr<VoiceBackendFactory>>
        backends_;
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using VoiceBackendFactory = voice_dialog::VoiceBackendFactory;
using VoiceDialogBackendRegistry = voice_dialog::VoiceDialogBackendRegistry;
} // namespace konodoki
