#!/usr/bin/env python3
import json
import os
import sys
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


MCP_SERVER_URL = os.environ.get("ELF3_ROBOT_MCP_URL", "http://127.0.0.1:8765/mcp")
REQUEST_TIMEOUT_SECONDS = float(os.environ.get("ELF3_ROBOT_MCP_TIMEOUT", "5"))

TOOLS = [
    {
        "name": "get_robot_info",
        "description": (
            "Get my current state, velocity command, orientation, angular "
            "velocity, dance status, and optionally my joint positions and "
            "joint velocities."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "include_joints": {
                    "type": "boolean",
                    "description": "Return my joint names, positions, and velocities when true.",
                    "default": False,
                },
            },
        },
    },
    {
        "name": "set_control_mode",
        "description": (
            "Change my control mode. Available modes: normal, "
            "zero_torque, pd_brake, initial_pos, dance, host, amp_run, "
            "normal_run. I will reject mode changes that are not allowed from "
            "my current state."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "mode": {
                    "type": "string",
                    "enum": [
                        "normal",
                        "zero_torque",
                        "pd_brake",
                        "initial_pos",
                        "dance",
                        "host",
                        "amp_run",
                        "normal_run",
                    ],
                    "description": "The control mode you want me to enter.",
                },
            },
            "required": ["mode"],
        },
    },
    {
        "name": "set_velocity",
        "description": (
            "Set my walking or running velocity while I am in normal, "
            "normal_run, or amp_run mode. The command automatically times out "
            "and returns my velocity control to the joystick."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "vx": {
                    "type": "number",
                    "description": "My forward velocity command in m/s. I clip it based on my current mode.",
                },
                "vy": {
                    "type": "number",
                    "description": "My lateral velocity command in m/s.",
                    "default": 0.0,
                },
                "dyaw": {
                    "type": "number",
                    "description": "My yaw rate command in rad/s.",
                    "default": 0.0,
                },
                "duration_sec": {
                    "type": "number",
                    "description": "How long I should hold this command. I clip this to 0.1..5.0 seconds.",
                    "default": 1.0,
                },
            },
            "required": ["vx"],
        },
    },
    {
        "name": "stop_motion",
        "description": "Stop my motion immediately and return my velocity control to the joystick.",
        "inputSchema": {
            "type": "object",
            "properties": {},
        },
    },
    {
        "name": "set_dance_playing",
        "description": "Pause, resume, or toggle my dance playback while I am in dance mode.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "playing": {
                    "type": ["boolean", "null"],
                    "description": "true to make me continue dancing, false to pause me, null or omitted to toggle.",
                    "default": None,
                },
            },
        },
    },
]


def send(message):
    sys.stdout.write(json.dumps(message, ensure_ascii=False) + "\n")
    sys.stdout.flush()


def log(message):
    print(message, file=sys.stderr, flush=True)


def text_result(text, is_error=False):
    return {
        "content": [
            {
                "type": "text",
                "text": text,
            }
        ],
        "isError": is_error,
    }


def json_text_result(value, is_error=False):
    return text_result(json.dumps(value, ensure_ascii=False, indent=2), is_error=is_error)


def call_robot_mcp(method, params=None):
    payload = {
        "jsonrpc": "2.0",
        "id": 1,
        "method": method,
        "params": params or {},
    }
    body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
    request = Request(
        MCP_SERVER_URL,
        data=body,
        headers={
            "Content-Type": "application/json",
            "Accept": "application/json",
        },
        method="POST",
    )

    with urlopen(request, timeout=REQUEST_TIMEOUT_SECONDS) as response:
        response_body = response.read().decode("utf-8")

    result = json.loads(response_body)
    if "error" in result:
        raise RuntimeError(result["error"].get("message", str(result["error"])))
    return result.get("result", {})


def call_robot_tool(name, arguments):
    result = call_robot_mcp(
        "tools/call",
        {
            "name": name,
            "arguments": arguments or {},
        },
    )
    if isinstance(result, dict) and "content" in result:
        return result
    return json_text_result(result)


def handle_request(message):
    request_id = message.get("id")
    method = message.get("method")
    params = message.get("params", {}) or {}

    if method == "initialize":
        return {
            "jsonrpc": "2.0",
            "id": request_id,
            "result": {
                "protocolVersion": "2024-11-05",
                "capabilities": {"tools": {}},
                "serverInfo": {
                    "name": "elf3_robot_control",
                    "version": "1.0.0",
                },
            },
        }

    if method == "tools/list":
        return {
            "jsonrpc": "2.0",
            "id": request_id,
            "result": {"tools": TOOLS},
        }

    if method == "tools/call":
        name = params.get("name", "")
        arguments = params.get("arguments", {}) or {}
        if name not in {tool["name"] for tool in TOOLS}:
            return {
                "jsonrpc": "2.0",
                "id": request_id,
                "error": {
                    "code": -32601,
                    "message": f"unknown tool: {name}",
                },
            }

        try:
            return {
                "jsonrpc": "2.0",
                "id": request_id,
                "result": call_robot_tool(name, arguments),
            }
        except (HTTPError, URLError, TimeoutError, OSError, RuntimeError, json.JSONDecodeError) as exc:
            log(f"{name} failed: {exc}")
            return {
                "jsonrpc": "2.0",
                "id": request_id,
                "result": text_result(
                    f"robot MCP request failed: {exc}. "
                    f"Check that bxi_example_demo.py is running and listening on {MCP_SERVER_URL}",
                    is_error=True,
                ),
            }

    if method == "notifications/initialized":
        return None

    return {
        "jsonrpc": "2.0",
        "id": request_id,
        "error": {
            "code": -32601,
            "message": f"unknown method: {method}",
        },
    }


def main():
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            response = handle_request(json.loads(line))
        except Exception as exc:
            log(f"request failed: {exc}")
            response = {
                "jsonrpc": "2.0",
                "id": None,
                "error": {
                    "code": -32603,
                    "message": str(exc),
                },
            }
        if response is not None:
            send(response)


if __name__ == "__main__":
    main()
