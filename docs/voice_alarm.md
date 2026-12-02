# 英文唤醒词与温度蜂鸣报警

## 唤醒词 see moon

唤醒词源文件 `models/kws/keywords_raw.txt` 只保留：

```text
SEE MOON #0.1 @seemun
```

读英文 **see moon**，不要逐字母拼读。`@seemun` 是检测结果名称；人物设定名字仍由人物提示词控制。`#0.1` 是检测阈值，降低更敏感，也可能增加误唤醒。

修改原文后运行：

```bash
cd ~/bxi_ws/bxi_voice
bash spawn_keywords.sh
```

生成的 `models/kws/keywords.txt` 应为：

```text
S IY1 M UW1 N #0.1 @seemun
```

不要直接把 SEE/MOON 单词写入音素文件。英文词典已经包含这两个单词，生成此唤醒词不需要 pypinyin。生成后重启 Voice。

## 超温本地蜂鸣

超过配置阈值后，终端和错误日志保留温度报警，并在当前扬声器队列播放三声短促的「滴、滴、滴」。蜂鸣为本地合成的 16 kHz 单声道 PCM，1000 Hz，每声 180 ms、间隔 120 ms，总长 780 ms；带 5 ms 淡入淡出，峰值不超过满幅的15%。不为温度报警请求云端 TTS。

报警复用当前音频流，不额外启动 aplay，也不抢占第二次声卡。正常对话语音仍由云端提供；蜂鸣使用现有播放队列，可能排在已经排队的对话音频之后。

阈值配置在所选 JSON 的根对象：

```json
"cpu_temperature": {
    "alarm_threshold_c": 60.0
}
```

当前 ELF4 ARM-01 保留用户设置的 60°C。省略配置时程序默认 10°C。温度取 CPU/SoC 相关传感器最高值，严格大于阈值才报警。

当前检查及重复报警间隔为20秒，位于 `src/main.cpp`：

```cpp
next_temperature_check = now + 20s;
```

每次检查若仍然超温，就排队三声蜂鸣。改 JSON 阈值后需重启；改源码间隔后需重新编译再重启。

```bash
cmake --build build --target bxi-voice -j4
./bin/bxi-voice
```

先停止已有 Voice，避免多个实例争用声卡。扬声器音量由 `amixer -c MIC sset PCM 80% unmute` 调整，实际百分比按听感设置；`say.sh` 的 timeout 秒数不是音量。

## 验证

```bash
g++ -std=c++17 -Wall -Wextra -Werror -Isrc/voice_dialog tests/test_temperature_alarm.cpp -o /tmp/test-temperature-alarm
/tmp/test-temperature-alarm

g++ -std=c++17 -Wall -Wextra -Werror -Isrc tests/test_cpu_temperature.cpp -o /tmp/test-cpu-temperature
/tmp/test-cpu-temperature
```

测试覆盖三声时长、间隔静音、峰值限制、淡入淡出端点、1000 Hz 主频及 CPU 温度读取。实际启动时应看到 `sherpa-onnx 唤醒词检测已启用`；超温时看到 `[CPU温度蜂鸣报警] 已排队：滴滴滴`，随后由现有 PortAudio 通路输出。
