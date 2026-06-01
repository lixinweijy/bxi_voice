#include "voice_dialog/mcp/McpPluginLoader.hpp"

#include "voice_dialog/mcp/mcp_plugin_api.h"
#include <csignal>
#include <dlfcn.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <ng-log/logging.h>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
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

struct StdioServerConfig {
    std::string name;
    std::string command;
    std::vector<std::string> args;
};

std::string json_string(Json const &value, char const *key)
{
    if (!value.is_object())
        return {};
    auto const &obj = value;
    auto *found = json_find(obj, key);
    if (!found || !found->is_string())
        return {};
    return found->get<std::string>();
}

std::vector<std::string> json_string_array(JsonObject const &obj,
                                           char const *key)
{
    std::vector<std::string> result;
    auto *value = json_find(obj, key);
    if (!value || !value->is_array())
        return result;
    for (auto const &item : *value) {
        if (item.is_string())
            result.emplace_back(item.get<std::string>());
    }
    return result;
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

bool write_all(int fd, std::string const &data)
{
    char const *current = data.data();
    size_t remaining = data.size();
    while (remaining > 0) {
        ssize_t written = ::write(fd, current, remaining);
        if (written <= 0)
            return false;
        current += written;
        remaining -= static_cast<size_t>(written);
    }
    return true;
}

std::string read_line(int fd)
{
    std::string line;
    char c{};
    while (true) {
        ssize_t n = ::read(fd, &c, 1);
        if (n <= 0)
            throw std::runtime_error("MCP stdio server closed stdout");
        if (c == '\n')
            break;
        if (c != '\r')
            line.push_back(c);
    }
    return line;
}

void validate_mcp_call_result(Json const &value);

class StdioMcpClient
    : public std::enable_shared_from_this<StdioMcpClient> {
public:
    explicit StdioMcpClient(StdioServerConfig config)
        : config_(std::move(config))
    {
        start();
        initialize();
    }

    ~StdioMcpClient()
    {
        if (stdin_fd_ >= 0)
            ::close(stdin_fd_);
        if (stdout_fd_ >= 0)
            ::close(stdout_fd_);
        if (pid_ > 0) {
            ::kill(pid_, SIGTERM);
            int status{};
            ::waitpid(pid_, &status, 0);
        }
    }

    std::vector<VoiceDialogMcpTool> list_tools()
    {
        JsonObject params;
        auto response = request("tools/list", std::move(params));
        auto const &obj = response;
        auto *result = json_find(obj, "result");
        if (!result || !result->is_object())
            throw std::runtime_error("MCP tools/list missing result object");
        auto *tools_value = json_find(*result, "tools");
        if (!tools_value || !tools_value->is_array())
            return {};

        std::vector<VoiceDialogMcpTool> tools;
        auto self = shared_from_this();
        for (auto const &tool_value : *tools_value) {
            if (!tool_value.is_object())
                continue;
            auto const &tool_obj = tool_value;
            VoiceDialogMcpTool tool;
            tool.name = json_string(tool_value, "name");
            tool.description = json_string(tool_value, "description");
            if (auto *schema = json_find(tool_obj, "inputSchema"))
                tool.input_schema = *schema;
            if (tool.name.empty())
                continue;

            std::string name = tool.name;
            tool.handler =
                [self, name](JsonObject const &arguments) {
                    return self->call_tool(name, arguments);
                };
            tools.push_back(std::move(tool));
        }
        return tools;
    }

    Json call_tool(std::string const &name,
                                 JsonObject const &arguments)
    {
        JsonObject params;
        params["name"] = name;
        params["arguments"] = arguments;
        auto response = request("tools/call", std::move(params));
        auto const &obj = response;
        if (auto *error = json_find(obj, "error")) {
            throw std::runtime_error("MCP stdio tools/call error: " +
                                     error->dump());
        }
        auto *result = json_find(obj, "result");
        if (!result)
            throw std::runtime_error("MCP stdio tools/call missing result");
        validate_mcp_call_result(*result);
        return *result;
    }

private:
    void start()
    {
        int in_pipe[2]{};
        int out_pipe[2]{};
        if (::pipe(in_pipe) != 0 || ::pipe(out_pipe) != 0)
            throw std::runtime_error("failed to create MCP stdio pipes");

        pid_ = ::fork();
        if (pid_ < 0)
            throw std::runtime_error("failed to fork MCP stdio server");

        if (pid_ == 0) {
            ::dup2(in_pipe[0], STDIN_FILENO);
            ::dup2(out_pipe[1], STDOUT_FILENO);
            ::close(in_pipe[0]);
            ::close(in_pipe[1]);
            ::close(out_pipe[0]);
            ::close(out_pipe[1]);

            std::vector<std::string> argv_storage;
            argv_storage.push_back(config_.command);
            argv_storage.insert(argv_storage.end(), config_.args.begin(),
                                config_.args.end());
            std::vector<char *> argv;
            for (auto &arg : argv_storage)
                argv.push_back(arg.data());
            argv.push_back(nullptr);
            ::execvp(config_.command.c_str(), argv.data());
            _exit(127);
        }

        ::close(in_pipe[0]);
        ::close(out_pipe[1]);
        stdin_fd_ = in_pipe[1];
        stdout_fd_ = out_pipe[0];
    }

    void initialize()
    {
        JsonObject params;
        params["protocolVersion"] = "2024-11-05";
        JsonObject capabilities;
        params["capabilities"] = std::move(capabilities);
        JsonObject client_info;
        client_info["name"] = "bxi-voice";
        client_info["version"] = "1.0.0";
        params["clientInfo"] = std::move(client_info);
        request("initialize", std::move(params));

        JsonObject notification;
        notification["jsonrpc"] = "2.0";
        notification["method"] = "notifications/initialized";
        send(notification);
    }

    Json request(std::string method, JsonObject params)
    {
        std::lock_guard<std::mutex> lock(mu_);
        int id = next_id_++;
        JsonObject request;
        request["jsonrpc"] = "2.0";
        request["id"] = id;
        request["method"] = std::move(method);
        request["params"] = std::move(params);
        send(request);

        while (true) {
            auto response = read_message();
            if (!response.is_object())
                continue;
            auto const &obj = response;
            auto *response_id = json_find(obj, "id");
            if (!response_id || !response_id->is_number_integer() ||
                response_id->get<int>() != id) {
                continue;
            }
            return response;
        }
    }

    void send(JsonObject const &message)
    {
        std::string line = message.dump();
        line.push_back('\n');
        if (!write_all(stdin_fd_, line))
            throw std::runtime_error("failed to write MCP stdio message");
    }

    Json read_message()
    {
        std::string line = read_line(stdout_fd_);
        return Json::parse(line);
    }

    StdioServerConfig config_;
    pid_t pid_{ -1 };
    int stdin_fd_{ -1 };
    int stdout_fd_{ -1 };
    std::mutex mu_;
    int next_id_{ 1 };
};

void validate_mcp_call_result(Json const &value)
{
    if (!value.is_object())
        throw std::runtime_error("MCP tool result must be a JSON object");
    auto const &obj = value;
    auto *content = json_find(obj, "content");
    if (!content || !content->is_array()) {
        throw std::runtime_error(
            "MCP tool result must contain content array");
    }
    if (auto *is_error = json_find(obj, "isError");
        is_error && !is_error->is_boolean()) {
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
        tool.input_schema = Json::parse(definition->input_schema_json);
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
            JsonObject const &arguments) -> Json {
        (void)plugin;
        std::string arguments_json = arguments.dump();
        char *raw_result = call(arguments_json.c_str(), user_data);
        if (!raw_result)
            throw std::runtime_error("MCP plugin returned null result");

        std::string result_json(raw_result);
        if (free_result)
            free_result(raw_result, user_data);

        Json result = Json::parse(result_json);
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

    return std::move(context.tools);
}

std::vector<std::string> plugin_dirs_from_config(Json const &config)
{
    std::vector<std::string> dirs;
    if (!config.is_object())
        return dirs;
    auto const &root = config;
    auto *mcp = json_find(root, "mcp");
    if (!mcp || !mcp->is_object())
        return dirs;

    auto const &mcp_obj = *mcp;
    auto *plugin_dirs = json_find(mcp_obj, "plugin_dirs");
    if (plugin_dirs && plugin_dirs->is_array()) {
        for (auto const &dir : *plugin_dirs) {
            if (dir.is_string())
                dirs.emplace_back(dir.get<std::string>());
        }
    }

    std::string single_dir = json_string(*mcp, "plugin_dir");
    if (!single_dir.empty())
        dirs.push_back(std::move(single_dir));
    return dirs;
}

std::vector<std::string> plugin_files_from_config(
    Json const &config)
{
    std::vector<std::string> files;
    if (!config.is_object())
        return files;
    auto const &root = config;
    auto *mcp = json_find(root, "mcp");
    if (!mcp || !mcp->is_object())
        return files;

    auto const &mcp_obj = *mcp;
    auto *plugins = json_find(mcp_obj, "plugins");
    if (plugins && plugins->is_array()) {
        for (auto const &plugin : *plugins) {
            if (plugin.is_string())
                files.emplace_back(plugin.get<std::string>());
        }
    }

    std::string single_plugin = json_string(*mcp, "plugin");
    if (!single_plugin.empty())
        files.push_back(std::move(single_plugin));
    return files;
}

std::vector<StdioServerConfig> stdio_servers_from_config(
    Json const &config)
{
    std::vector<StdioServerConfig> servers;
    if (!config.is_object())
        return servers;
    auto const &root = config;
    auto *mcp = json_find(root, "mcp");
    if (!mcp || !mcp->is_object())
        return servers;

    auto const &mcp_obj = *mcp;
    auto append_servers = [&servers](Json const *value) {
        if (!value || !value->is_array())
            return;
        for (auto const &item : *value) {
            if (!item.is_object())
                continue;
            auto const &obj = item;
            StdioServerConfig server;
            server.name = json_string(item, "name");
            server.command = json_string(item, "command");
            server.args = json_string_array(obj, "args");
            if (!server.command.empty())
                servers.push_back(std::move(server));
        }
    };

    append_servers(json_find(mcp_obj, "stdio_servers"));
    append_servers(json_find(mcp_obj, "python_servers"));
    return servers;
}

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_stdio_server(StdioServerConfig config)
{
    try {
        std::string name = config.name.empty() ? config.command : config.name;
        std::cout << "正在启动 MCP stdio server: " << name << std::endl;
        auto client = std::make_shared<StdioMcpClient>(std::move(config));
        auto tools = client->list_tools();
        std::cout << "MCP stdio server 已加载 tools=" << tools.size()
                  << std::endl;
        return tools;
    } catch (std::exception const &e) {
        LOG(ERROR) << "MCP stdio server 加载失败: " << e.what();
        return {};
    }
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
load_mcp_tools_from_config(Json const &config)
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
    for (auto const &server : stdio_servers_from_config(config)) {
        auto loaded = load_mcp_tools_from_stdio_server(server);
        tools.insert(tools.end(), std::make_move_iterator(loaded.begin()),
                     std::make_move_iterator(loaded.end()));
    }
    std::cout << "MCP 工具加载完成，总数: " << tools.size() << std::endl;
    return tools;
}

} // namespace konodoki::voice_dialog
