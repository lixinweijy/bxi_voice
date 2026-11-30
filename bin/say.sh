#!/bin/bash
# say.sh - 让 Elf3Doubao 把指定文本合成并播放（走当前可用的直连声卡通路）
# 用法: ./say.sh "要说的内容"
# 说明: TTS 由服务端合成（需联网），配置用 config/doubao.json；播放完自动退出
[ $# -ge 1 ] || { echo "用法: $0 \"要说的内容\""; exit 2; }
cd "$(dirname "$0")/.." || exit 1
pkill -SIGINT -f '[b]xi-voice' 2>/dev/null   # 避免声卡被其它实例占用
sleep 1
timeout -s INT 25 ./build/bxi-voice --config config/doubao.json --hello "$*" 2>&1 \
  | grep -vE "^ALSA|^Cannot connect|^JackShm|jack server|^snd_"
