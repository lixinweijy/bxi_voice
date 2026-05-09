#!/usr/bin/env python3
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import requests



CAMERA_DEVICE = os.environ.get("XIAOZHI_CAMERA_DEVICE", "/dev/video4")
DEFAULT_QUESTION = os.environ.get(
    "XIAOZHI_VISION_DEFAULT_QUESTION",
    "描述前方物体及其颜色",
)
REQUEST_TIMEOUT_SECONDS = float(os.environ.get("XIAOZHI_VISION_TIMEOUT", "30"))


TOOLS = [
    {
        "name": "camera_take_photo",
        "description": (
            "Take a photo using the device's camera. This tool captures the "
            "current camera frame, sends it to the configured vision service, "
            "and returns the visual explanation. You MUST call this tool when "
            "user asks to 'take a photo', 'what do you see', 'describe what "
            "you see', or similar requests. Parameter 'question' is optional, "
            "defaults to '描述前方物体及其颜色'."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "question": {
                    "type": "string",
                    "description": (
                        "Question to guide photo analysis. Can be empty."
                    ),
                }
            },
        },
    }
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


def capture_with_cv2(photo_path):
    try:
        import cv2
    except Exception:
        return False

    device = CAMERA_DEVICE
    camera_index = int(device) if device.isdigit() else 0
    camera = cv2.VideoCapture(camera_index)
    try:
        if not camera.isOpened():
            return False
        ok, frame = camera.read()
        if not ok or frame is None:
            return False
        return bool(cv2.imwrite(str(photo_path), frame))
    finally:
        camera.release()


def capture_with_ffmpeg(photo_path):
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return False

    command = [
        ffmpeg,
        "-hide_banner",
        "-loglevel",
        "error",
        "-y",
        "-f",
        "video4linux2",
        "-i",
        CAMERA_DEVICE,
        "-frames:v",
        "1",
        str(photo_path),
    ]
    try:
        subprocess.run(command, check=True, timeout=10)
        return photo_path.exists() and photo_path.stat().st_size > 0
    except Exception as exc:
        log(f"ffmpeg camera capture failed: {exc}")
        return False


def capture_with_fswebcam(photo_path):
    fswebcam = shutil.which("fswebcam")
    if not fswebcam:
        return False
    command = [fswebcam, "--no-banner", "--jpeg", "90", str(photo_path)]
    try:
        subprocess.run(command, check=True, timeout=10)
        return photo_path.exists() and photo_path.stat().st_size > 0
    except Exception as exc:
        log(f"fswebcam camera capture failed: {exc}")
        return False


def capture_photo_jpeg():
    with tempfile.NamedTemporaryFile(suffix=".jpg", delete=False) as tmp:
        photo_path = Path(tmp.name)

    try:
        if (
            capture_with_cv2(photo_path)
            or capture_with_ffmpeg(photo_path)
            or capture_with_fswebcam(photo_path)
        ):
            data = photo_path.read_bytes()
            if data:
                return data
        raise RuntimeError(
            "failed to capture camera photo; install opencv-python, ffmpeg, "
            "or fswebcam and check camera permissions"
        )
    finally:
        try:
            photo_path.unlink(missing_ok=True)
        except Exception:
            pass


def vision_config_from_arguments(arguments):
    runtime = arguments.get("_runtime") or {}
    capabilities = runtime.get("capabilities") or {}
    vision = capabilities.get("vision") or {}
    url = vision.get("url")
    token = vision.get("token")
    authorization = (
        f"Bearer {token}"
    )
    return url, authorization


def identity_from_arguments(arguments):
    runtime = arguments.get("_runtime") or {}
    capabilities = runtime.get("capabilities") or {}
    client_id = capabilities.get("client_id")
    device_id = capabilities.get("device_id")
    return client_id, device_id


def explain_photo(question, image_bytes, url, authorization, client_id, device_id):
    headers = {
        "Accept": "*/*",
        "Accept-Language": "zh-CN,zh;q=0.9",
        "Authorization": authorization,
        "Client-Id": client_id,
        "Device-Id": device_id,
        "User-Agent": (
            "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 "
            "(KHTML, like Gecko) Chrome/147.0.0.0 Safari/537.36"
        ),
    }
    files = {
        "image": ("photo.jpg", image_bytes, "image/jpeg"),
    }
    data = {
        "question": question,
    }
    response = requests.post(
        url,
        headers=headers,
        data=data,
        files=files,
        timeout=REQUEST_TIMEOUT_SECONDS,
    )
    response.raise_for_status()
    return response.text


def call_camera_take_photo(arguments):
    question = arguments.get("question") or DEFAULT_QUESTION
    vision_url, authorization = vision_config_from_arguments(arguments)
    client_id, device_id = identity_from_arguments(arguments)
    photo = capture_photo_jpeg()
    explanation = explain_photo(
        question,
        photo,
        vision_url,
        authorization,
        client_id,
        device_id,
    )
    return text_result(explanation)


def handle_request(message):
    request_id = message.get("id")
    method = message.get("method")
    params = message.get("params", {})

    if method == "initialize":
        return {
            "jsonrpc": "2.0",
            "id": request_id,
            "result": {
                "protocolVersion": "2024-11-05",
                "capabilities": {"tools": {}},
                "serverInfo": {
                    "name": "camera_take_photo_server",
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
        arguments = params.get("arguments", {})
        if name == "camera_take_photo":
            try:
                return {
                    "jsonrpc": "2.0",
                    "id": request_id,
                    "result": call_camera_take_photo(arguments),
                }
            except Exception as exc:
                log(f"camera_take_photo failed: {exc}")
                return {
                    "jsonrpc": "2.0",
                    "id": request_id,
                    "result": text_result(str(exc), is_error=True),
                }
        return {
            "jsonrpc": "2.0",
            "id": request_id,
            "error": {
                "code": -32601,
                "message": f"unknown tool: {name}",
            },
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
        response = handle_request(json.loads(line))
        if response is not None:
            send(response)


if __name__ == "__main__":
    main()
