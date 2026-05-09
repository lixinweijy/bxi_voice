#include "voice_dialog/mcp/mcp_plugin_api.h"

#include <cstdlib>
#include <cstring>
#include <string>

namespace
{
char *dup_string(std::string const &value)
{
    auto *result = static_cast<char *>(std::malloc(value.size() + 1));
    if (!result)
        return nullptr;
    std::memcpy(result, value.c_str(), value.size() + 1);
    return result;
}

void free_string(char *value, void *user_data)
{
    (void)user_data;
    std::free(value);
}

char *get_device_status(const char *arguments_json, void *user_data)
{
    (void)arguments_json;
    (void)user_data;
    return dup_string(
        R"({"content":[{"type":"text","text":"{\"audio_speaker\":{\"volume\":50},\"screen\":{\"brightness\":80},\"network\":{\"connected\":true}}"}],"isError":false})");
}

char *take_photo(const char *arguments_json, void *user_data)
{
    (void)arguments_json;
    (void)user_data;
    return dup_string(
        R"({"content":[{"type":"text","text":"当前示例插件还没有接入摄像头采集实现。"}],"isError":true})");
}

char *set_volume(const char *arguments_json, void *user_data)
{
    (void)arguments_json;
    (void)user_data;
    return dup_string(
        R"({"content":[{"type":"text","text":"音量设置请求已收到。"}],"isError":false})");
}

char *set_brightness(const char *arguments_json, void *user_data)
{
    (void)arguments_json;
    (void)user_data;
    return dup_string(
        R"({"content":[{"type":"text","text":"屏幕亮度设置请求已收到。"}],"isError":false})");
}
} // namespace

extern "C" int voice_dialog_mcp_register(
    VoiceDialogMcpRegistrar *registrar)
{
    if (!registrar ||
        registrar->api_version != VOICE_DIALOG_MCP_PLUGIN_API_VERSION ||
        !registrar->add_tool) {
        return 0;
    }

    VoiceDialogMcpToolDefinition camera;
    camera.name = "self_camera_take_photo";
    camera.description =
        "Take a photo using the device's camera. This tool captures the "
        "current camera frame and returns the image data. You MUST call this "
        "tool when user asks to 'take a photo', 'what do you see', 'describe "
        "what you see', or similar requests. After getting the photo data, "
        "describe what you see in the image. Parameter 'question' is optional, "
        "defaults to 'describe objects seen'.";
    camera.input_schema_json =
        R"({"type":"object","properties":{"question":{"type":"string","description":"Question to guide the photo analysis, e.g., 'describe the objects seen'. Can be empty."}}})";
    camera.call = take_photo;
    camera.free_result = free_string;
    camera.user_data = nullptr;
    if (!registrar->add_tool(registrar, &camera))
        return 0;

    VoiceDialogMcpToolDefinition status;
    status.name = "self.get_device_status";
    status.description =
        "Provides the real-time information of the device.";
    status.input_schema_json = R"({"type":"object","properties":{}})";
    status.call = get_device_status;
    status.free_result = free_string;
    status.user_data = nullptr;
    if (!registrar->add_tool(registrar, &status))
        return 0;

    VoiceDialogMcpToolDefinition volume;
    volume.name = "self.audio_speaker.set_volume";
    volume.description = "Set the volume of the audio speaker.";
    volume.input_schema_json =
        R"({"type":"object","properties":{"volume":{"type":"integer","minimum":0,"maximum":100}},"required":["volume"]})";
    volume.call = set_volume;
    volume.free_result = free_string;
    volume.user_data = nullptr;
    if (!registrar->add_tool(registrar, &volume))
        return 0;

    VoiceDialogMcpToolDefinition brightness;
    brightness.name = "self.screen.set_brightness";
    brightness.description = "Set the brightness of the screen.";
    brightness.input_schema_json =
        R"({"type":"object","properties":{"brightness":{"type":"integer","minimum":0,"maximum":100}},"required":["brightness"]})";
    brightness.call = set_brightness;
    brightness.free_result = free_string;
    brightness.user_data = nullptr;
    if (!registrar->add_tool(registrar, &brightness))
        return 0;

    return 1;
}
