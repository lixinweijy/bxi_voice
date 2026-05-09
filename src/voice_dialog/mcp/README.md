# MCP 插件说明

MCP 工具插件只需要遵守标准 MCP 工具语义，不需要知道小智、豆包或其它后端的私有协议。

后端职责：

- Xiaozhi 后端把标准 MCP tools 列表包成自己的 `{"type":"mcp","payload":...}`。
- Xiaozhi 后端把服务端 `tools/call` 请求转成标准 MCP 工具调用。
- Xiaozhi 后端把插件返回的标准 MCP `CallToolResult` 包回私有协议。

插件职责：

- 导出 `voice_dialog_mcp_register`。
- 注册一个或多个工具。
- handler 接收 `arguments_json`。
- handler 返回标准 MCP `CallToolResult` JSON 字符串。

## 插件导出函数

```cpp
#include "voice_dialog/mcp/mcp_plugin_api.h"

extern "C" int voice_dialog_mcp_register(
    VoiceDialogMcpRegistrar *registrar)
{
    // registrar->add_tool(...)
    return 1;
}
```

## 返回结果格式

handler 必须返回标准 MCP `CallToolResult`：

```json
{
  "content": [
    {
      "type": "text",
      "text": "ok"
    }
  ],
  "isError": false
}
```

如果工具失败，也返回 MCP result，并把 `isError` 设为 `true`：

```json
{
  "content": [
    {
      "type": "text",
      "text": "camera not available"
    }
  ],
  "isError": true
}
```

插件返回的字符串如果是动态分配的，需要提供 `free_result` 回调释放。

## 配置加载目录或文件

在后端配置 JSON 中可以传入插件目录，也可以传入具体 `.so` 文件：

```json
{
  "mcp": {
    "plugin_dirs": ["mcp_plugins"],
    "plugins": ["mcp_plugins/example_device_tools.so"]
  }
}
```

`plugin_dirs` 会扫描目录下的所有共享库文件。`plugins` 只加载明确列出的共享库文件。

也支持单项写法：

```json
{
  "mcp": {
    "plugin_dir": "mcp_plugins",
    "plugin": "mcp_plugins/example_device_tools.so"
  }
}
```

如果 `plugin_dirs` 里传入的是 `.so` 文件路径，程序也会直接加载该文件。

## Python stdio MCP Server

除了 `.so` 插件，也支持启动 Python MCP server 子进程。C++ 主程序会通过 stdin/stdout 和 Python 进程交换标准 MCP JSON-RPC 消息：

- 启动子进程。
- 发送 `initialize`。
- 发送 `notifications/initialized`。
- 调用 `tools/list` 获取工具列表。
- 小智后端收到 `tools/call` 后，C++ 会转发给 Python server 的 `tools/call`。
- Python 返回标准 MCP `CallToolResult`，再由小智后端包成私有协议发回服务端。

配置示例：

```json
{
  "mcp": {
    "stdio_servers": [
      {
        "name": "python_example",
        "command": "python3",
        "args": ["mcp_plugins_py/example_stdio_server.py"]
      }
    ]
  }
}
```

也支持别名 `python_servers`：

```json
{
  "mcp": {
    "python_servers": [
      {
        "name": "camera_tools",
        "command": "python3",
        "args": ["mcp_plugins_py/camera_server.py"]
      }
    ]
  }
}
```

当前 stdio 传输实现遵循 MCP stdio 约定：每条 JSON-RPC 消息以换行分隔，消息内部不能包含裸换行。Python server 可以把日志写到 stderr，不要写到 stdout；stdout 必须只输出 JSON-RPC 消息。

仓库里有一个不依赖第三方 SDK 的最小示例：

```text
mcp_plugins_py/example_stdio_server.py
```

它暴露一个工具：

```text
python.echo
```

生产环境也可以用官方 Python MCP SDK 写 server，只要它使用 stdio transport 并提供 `tools/list`、`tools/call` 即可。

## 主程序手动注册

除了动态库插件，也可以在主程序里直接向 `VoiceDialogOptions` 注册 MCP 工具。这个方式适合工具逻辑本来就在主程序里，或者需要直接访问主程序对象、设备对象、状态缓存的场景。

示例：

```cpp
#include "voice_dialog/VoiceDialog.hpp"
#include <boost/json.hpp>

boost::json::value make_text_result(std::string text, bool is_error = false)
{
    boost::json::object item;
    item["type"] = "text";
    item["text"] = std::move(text);

    boost::json::array content;
    content.emplace_back(std::move(item));

    boost::json::object result;
    result["content"] = std::move(content);
    result["isError"] = is_error;
    return result;
}

konodoki::VoiceDialogOptions options(save_result, custom_reply,
                                     response_cb, hello);

konodoki::VoiceDialogMcpTool status_tool;
status_tool.name = "self.get_device_status";
status_tool.description = "Get current device status.";
status_tool.input_schema =
    boost::json::parse(R"({"type":"object","properties":{}})");
status_tool.handler = [](boost::json::object const &arguments) {
    (void)arguments;
    return make_text_result(
        R"({"audio_speaker":{"volume":50},"screen":{"brightness":80}})");
};

options.add_mcp_tool(std::move(status_tool));

auto voice_dialog = std::make_shared<konodoki::VoiceDialog>(
    "config/xiaozhi.json", std::move(options));
```

手动注册和插件注册可以同时使用。`VoiceDialog` 会先加载配置里的插件目录，再合并 `VoiceDialogOptions::mcp_tools` 中手动注册的工具。

手动注册的 handler 直接返回 `boost::json::value`，也必须是标准 MCP `CallToolResult`：

```json
{
  "content": [
    {
      "type": "text",
      "text": "ok"
    }
  ],
  "isError": false
}
```

如果工具名重复，当前不会自动去重；后端查找时会命中第一个同名工具。建议保证插件工具和手动工具的 `name` 全局唯一。

## 示例插件

示例在：

```text
mcp_plugins/example_device_tools.cpp
```

它会构建成：

```text
mcp_plugins/example_device_tools.so
```

新增工具时可以复制这个文件，改工具定义和 handler。
