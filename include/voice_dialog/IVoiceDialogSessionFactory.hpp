#pragma once

#include "voice_dialog/IVoiceDialogSession.hpp"
#include <boost/json.hpp>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace konodoki::voice_dialog
{

/**
 * 创建 IVoiceDialogSession。每种云端/API 提供一个工厂实现并注册到 VoiceDialogBackendRegistry。
 *
 * connection_config：该后端连接所需 JSON（如豆包整份 doubao.json）。
 */
class IVoiceDialogSessionFactory {
public:
    virtual ~IVoiceDialogSessionFactory() = default;

    /** 稳定标识，与配置文件里的 provider 字段对应，例如 "doubao"。 */
    virtual std::string backend_id() const = 0;

    virtual std::shared_ptr<IVoiceDialogSession>
    create(boost::json::value &connection_config,
           VoiceDialogSessionOptions options) = 0;
};

/** 全局后端注册表（进程级）。启动前注册自定义后端，或通过静态初始化注册默认后端。 */
class VoiceDialogBackendRegistry {
public:
    static VoiceDialogBackendRegistry &instance();

    void register_backend(std::unique_ptr<IVoiceDialogSessionFactory> factory);

    /** @return nullptr 若未注册 */
    IVoiceDialogSessionFactory *find(std::string const &backend_id) const;

private:
    VoiceDialogBackendRegistry() = default;

    mutable std::mutex mu_;
    std::unordered_map<std::string, std::unique_ptr<IVoiceDialogSessionFactory>>
        backends_;
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using IVoiceDialogSessionFactory = voice_dialog::IVoiceDialogSessionFactory;
using VoiceDialogBackendRegistry = voice_dialog::VoiceDialogBackendRegistry;
} // namespace konodoki
