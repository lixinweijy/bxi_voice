#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VOICE_DIALOG_MCP_PLUGIN_API_VERSION 1u
#define VOICE_DIALOG_MCP_REGISTER_SYMBOL "voice_dialog_mcp_register"

typedef char *(*VoiceDialogMcpToolCallFn)(const char *arguments_json,
                                          void *user_data);
typedef void (*VoiceDialogMcpFreeStringFn)(char *value, void *user_data);

typedef struct VoiceDialogMcpToolDefinition {
    const char *name;
    const char *description;
    const char *input_schema_json;
    VoiceDialogMcpToolCallFn call;
    VoiceDialogMcpFreeStringFn free_result;
    void *user_data;
} VoiceDialogMcpToolDefinition;

typedef struct VoiceDialogMcpRegistrar VoiceDialogMcpRegistrar;

typedef int (*VoiceDialogMcpAddToolFn)(
    VoiceDialogMcpRegistrar *registrar,
    const VoiceDialogMcpToolDefinition *definition);

struct VoiceDialogMcpRegistrar {
    uint32_t api_version;
    void *context;
    VoiceDialogMcpAddToolFn add_tool;
};

typedef int (*VoiceDialogMcpRegisterPluginFn)(
    VoiceDialogMcpRegistrar *registrar);

#ifdef __cplusplus
}
#endif
