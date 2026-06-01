#include "XiaozhiMcpCodec.hpp"

#include <utility>

namespace konodoki
{

namespace
{
std::string string_field(nlohmann::json const &obj, char const *key)
{
    if (!obj.is_object())
        return {};
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_string())
        return {};
    return value->get<std::string>();
}

nlohmann::json object_field(nlohmann::json const &obj, char const *key)
{
    if (!obj.is_object())
        return {};
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_object())
        return {};
    return *value;
}

nlohmann::json make_mcp_event(std::string const &session_id,
                              nlohmann::json payload)
{
    nlohmann::json event;
    event["session_id"] = session_id;
    event["type"] = "mcp";
    event["payload"] = std::move(payload);
    return event;
}

nlohmann::json make_result_payload(nlohmann::json id, nlohmann::json result)
{
    nlohmann::json payload;
    payload["jsonrpc"] = "2.0";
    payload["id"] = std::move(id);
    payload["result"] = std::move(result);
    return payload;
}
} // namespace

XiaozhiMcpRequest decode_xiaozhi_mcp_request(nlohmann::json const &payload)
{
    XiaozhiMcpRequest request;
    if (!payload.is_object()) {
        return request;
    }

    if (auto id_value = payload.find("id"); id_value != payload.end()) {
        request.id = *id_value;
    }

    std::string method = string_field(payload, "method");
    if (method == "initialize") {
        request.type = XiaozhiMcpRequestType::Initialize;
        request.params = object_field(payload, "params");
    } else if (method == "tools/list") {
        request.type = XiaozhiMcpRequestType::ToolsList;
    } else if (method == "tools/call") {
        request.type = XiaozhiMcpRequestType::ToolsCall;
        request.params = object_field(payload, "params");
        request.tool_name = string_field(request.params, "name");
        request.tool_arguments = object_field(request.params, "arguments");
    }
    return request;
}

nlohmann::json make_xiaozhi_mcp_initialize_result_event(
    std::string const &session_id, nlohmann::json id)
{
    nlohmann::json server_info;
    server_info["name"] = "bxi-voice";
    server_info["version"] = "1.0.0";

    nlohmann::json capabilities;
    nlohmann::json tools;
    capabilities["tools"] = std::move(tools);

    nlohmann::json result;
    result["protocolVersion"] = "2024-11-05";
    result["capabilities"] = std::move(capabilities);
    result["serverInfo"] = std::move(server_info);

    return make_mcp_event(session_id,
                          make_result_payload(std::move(id),
                                              std::move(result)));
}

nlohmann::json make_xiaozhi_mcp_tools_result_event(
    std::string const &session_id, nlohmann::json id,
    std::vector<voice_dialog::VoiceDialogMcpTool> const &tools_config)
{
    nlohmann::json tools;
    for (auto const &tool : tools_config) {
        if (tool.name.empty())
            continue;

        nlohmann::json item;
        item["name"] = tool.name;
        item["description"] = tool.description;
        if (tool.input_schema.is_null()) {
            nlohmann::json schema;
            schema["type"] = "object";
            nlohmann::json properties;
            schema["properties"] = std::move(properties);
            item["inputSchema"] = std::move(schema);
        } else {
            item["inputSchema"] = tool.input_schema;
        }
        tools.emplace_back(std::move(item));
    }

    nlohmann::json result;
    result["tools"] = std::move(tools);
    return make_mcp_event(session_id,
                          make_result_payload(std::move(id),
                                              std::move(result)));
}

nlohmann::json make_xiaozhi_mcp_result_event(std::string const &session_id,
                                             nlohmann::json id,
                                             nlohmann::json result)
{
    return make_mcp_event(session_id,
                          make_result_payload(std::move(id),
                                              std::move(result)));
}

nlohmann::json make_xiaozhi_mcp_error_event(std::string const &session_id,
                                            nlohmann::json id, int code,
                                            std::string message)
{
    nlohmann::json error;
    error["code"] = code;
    error["message"] = std::move(message);

    nlohmann::json payload;
    payload["jsonrpc"] = "2.0";
    payload["id"] = std::move(id);
    payload["error"] = std::move(error);
    return make_mcp_event(session_id, std::move(payload));
}

nlohmann::json make_xiaozhi_mcp_tool_arguments(
    nlohmann::json const &arguments,
    nlohmann::json const &runtime_capabilities)
{
    nlohmann::json merged = arguments;
    if (!runtime_capabilities.empty()) {
        nlohmann::json runtime;
        runtime["capabilities"] = runtime_capabilities;
        merged["_runtime"] = std::move(runtime);
    }
    return merged;
}

nlohmann::json xiaozhi_mcp_capabilities(nlohmann::json const &params)
{
    return object_field(params, "capabilities");
}

std::string xiaozhi_mcp_vision_url(nlohmann::json const &runtime_capabilities)
{
    auto vision = runtime_capabilities.find("vision");
    if (vision == runtime_capabilities.end() || !vision->is_object()) {
        return {};
    }
    return string_field(*vision, "url");
}

} // namespace konodoki
