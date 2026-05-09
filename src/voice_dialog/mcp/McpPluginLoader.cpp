#include "voice_dialog/mcp/McpPluginLoader.hpp"

#include "voice_dialog/mcp/mcp_plugin_api.h"
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>
#include <dlfcn.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <ng-log/logging.h>
#include <stdexcept>
#include <string>
#include <utility>

namespace konodoki::voice_dialog
{

namespace
{
struct LoadedPlugin {
    explicit LoadedPlugin(std::string path)
        : path(std::move(path))
    {
    }

    ~LoadedPlugin()
    {
        if (handle)
            dlclose(handle);
    }

    std::string path;
    void *handle{};
};

struct RegistrationContext {
    std::shared_ptr<LoadedPlugin> plugin;
    std::vector<VoiceDialogMcpTool> tools;
};

std::string json_string(boost::json::value const &value, char const *key)
{
    if (!value.is_object())
        return {};
    auto const &obj = value.as_object();
    auto *found = obj.if_contains(key);
    if (!found || !found->is_string())
        return {};
    return std::string(found->as_string().c_str());
}

bool is_shared_library_path(std::filesystem::path const &path)
{
    auto ext = path.extension().string();
#if defined(__APPLE__)
    return ext == ".dylib" || ext == ".so";
#elif defined(_WIN32)
    return ext == ".dll";
#else
    return ext == ".so";
#endif
}

void validate_mcp_call_result(boost::json::value const &value)
{
    if (!value.is_object())
        throw std::runtime_error("MCP tool result must be a JSON object");
    auto const &obj = value.as_object();
    auto *content = obj.if_contains("content");
    if (!content || !content->is_array()) {
        throw std::runtime_error(
            "MCP tool result must contain content array");
    }
    if (auto *is_error = obj.if_contains("isError");
        is_error && !is_error->is_bool()) {
        throw std::runtime_error("MCP tool result isError must be boolean");
    }
}

int add_tool_callback(VoiceDialogMcpRegistrar *registrar,
                      VoiceDialogMcpToolDefinition const *definition)
{
    if (!registrar || !registrar->context || !definition ||
        !definition->name || !definition->input_schema_json ||
        !definition->call) {
        return 0;
    }

    auto *context = static_cast<RegistrationContext *>(registrar->context);

    VoiceDialogMcpTool tool;
    tool.name = definition->name;
    tool.description = definition->description ? definition->description : "";
    try {
        tool.input_schema = boost::json::parse(definition->input_schema_json);
    } catch (std::exception const &e) {
        LOG(ERROR) << "MCP 插件工具 input_schema_json 解析失败: "
                   << tool.name << " error=" << e.what();
        return 0;
    }

    auto plugin = context->plugin;
    auto call = definition->call;
    auto free_result = definition->free_result;
    auto user_data = definition->user_data;
    tool.handler =
        [plugin, call, free_result, user_data](
            boost::json::object const &arguments) -> boost::json::value {
        (void)plugin;
        std::string arguments_json = boost::json::serialize(arguments);
        char *raw_result = call(arguments_json.c_str(), user_data);
        if (!raw_result)
            throw std::runtime_error("MCP plugin returned null result");

        std::string result_json(raw_result);
        if (free_result)
            free_result(raw_result, user_data);

        boost::json::value result = boost::json::parse(result_json);
        validate_mcp_call_result(result);
        return result;
    };

    context->tools.push_back(std::move(tool));
    return 1;
}

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_plugin_file(std::filesystem::path const &path)
{
    auto plugin = std::make_shared<LoadedPlugin>(path.string());
    plugin->handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!plugin->handle) {
        LOG(ERROR) << "MCP 插件加载失败: " << path.string()
                   << " error=" << dlerror();
        return {};
    }

    dlerror();
    auto *symbol = dlsym(plugin->handle, VOICE_DIALOG_MCP_REGISTER_SYMBOL);
    auto *error = dlerror();
    if (error || !symbol) {
        LOG(ERROR) << "MCP 插件缺少注册函数 "
                   << VOICE_DIALOG_MCP_REGISTER_SYMBOL << ": "
                   << path.string();
        return {};
    }

    auto register_plugin =
        reinterpret_cast<VoiceDialogMcpRegisterPluginFn>(symbol);

    RegistrationContext context;
    context.plugin = plugin;
    VoiceDialogMcpRegistrar registrar;
    registrar.api_version = VOICE_DIALOG_MCP_PLUGIN_API_VERSION;
    registrar.context = &context;
    registrar.add_tool = add_tool_callback;

    if (!register_plugin(&registrar)) {
        LOG(ERROR) << "MCP 插件注册失败: " << path.string();
        return {};
    }

    LOG(INFO) << "MCP 插件已加载: " << path.string()
              << " tools=" << context.tools.size();
    return std::move(context.tools);
}

std::vector<std::string> plugin_dirs_from_config(boost::json::value const &config)
{
    std::vector<std::string> dirs;
    if (!config.is_object())
        return dirs;
    auto const &root = config.as_object();
    auto *mcp = root.if_contains("mcp");
    if (!mcp || !mcp->is_object())
        return dirs;

    auto const &mcp_obj = mcp->as_object();
    auto *plugin_dirs = mcp_obj.if_contains("plugin_dirs");
    if (plugin_dirs && plugin_dirs->is_array()) {
        for (auto const &dir : plugin_dirs->as_array()) {
            if (dir.is_string())
                dirs.emplace_back(dir.as_string().c_str());
        }
    }

    std::string single_dir = json_string(*mcp, "plugin_dir");
    if (!single_dir.empty())
        dirs.push_back(std::move(single_dir));
    return dirs;
}

std::vector<std::string> plugin_files_from_config(
    boost::json::value const &config)
{
    std::vector<std::string> files;
    if (!config.is_object())
        return files;
    auto const &root = config.as_object();
    auto *mcp = root.if_contains("mcp");
    if (!mcp || !mcp->is_object())
        return files;

    auto const &mcp_obj = mcp->as_object();
    auto *plugins = mcp_obj.if_contains("plugins");
    if (plugins && plugins->is_array()) {
        for (auto const &plugin : plugins->as_array()) {
            if (plugin.is_string())
                files.emplace_back(plugin.as_string().c_str());
        }
    }

    std::string single_plugin = json_string(*mcp, "plugin");
    if (!single_plugin.empty())
        files.push_back(std::move(single_plugin));
    return files;
}
} // namespace

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_directory(std::string const &directory)
{
    std::vector<VoiceDialogMcpTool> tools;
    std::filesystem::path dir(directory);
    if (!std::filesystem::exists(dir)) {
        LOG(WARNING) << "MCP 插件路径不存在: " << directory;
        return tools;
    }
    if (std::filesystem::is_regular_file(dir) && is_shared_library_path(dir)) {
        return load_mcp_tools_from_plugin_file(dir);
    }
    if (!std::filesystem::is_directory(dir)) {
        LOG(WARNING) << "MCP 插件路径不是目录: " << directory;
        return tools;
    }

    for (auto const &entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file() ||
            !is_shared_library_path(entry.path())) {
            continue;
        }
        auto loaded = load_mcp_tools_from_plugin_file(entry.path());
        tools.insert(tools.end(), std::make_move_iterator(loaded.begin()),
                     std::make_move_iterator(loaded.end()));
    }
    return tools;
}

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_plugin(std::string const &path)
{
    std::filesystem::path plugin_path(path);
    if (!std::filesystem::exists(plugin_path)) {
        LOG(WARNING) << "MCP 插件文件不存在: " << path;
        return {};
    }
    if (!std::filesystem::is_regular_file(plugin_path) ||
        !is_shared_library_path(plugin_path)) {
        LOG(WARNING) << "MCP 插件路径不是共享库文件: " << path;
        return {};
    }
    return load_mcp_tools_from_plugin_file(plugin_path);
}

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_config(boost::json::value const &config)
{
    std::vector<VoiceDialogMcpTool> tools;
    for (auto const &dir : plugin_dirs_from_config(config)) {
        auto loaded = load_mcp_tools_from_directory(dir);
        tools.insert(tools.end(), std::make_move_iterator(loaded.begin()),
                     std::make_move_iterator(loaded.end()));
    }
    for (auto const &plugin : plugin_files_from_config(config)) {
        auto loaded = load_mcp_tools_from_plugin(plugin);
        tools.insert(tools.end(), std::make_move_iterator(loaded.begin()),
                     std::make_move_iterator(loaded.end()));
    }
    return tools;
}

} // namespace konodoki::voice_dialog
