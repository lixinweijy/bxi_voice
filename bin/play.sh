#!/bin/bash
# play.sh - 用硬件声卡直接播放任意音频文件（不经 PulseAudio）
# 用法: ./play.sh <file.wav> [更多 aplay 参数]
# 说明: 程序（bxi-voice）运行时声卡被独占，先停掉再放
[ $# -ge 1 ] || { echo "用法: $0 <file.wav>"; exit 2; }
exec aplay -D plughw:3,0 "$@"
