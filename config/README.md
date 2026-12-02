# bxi_voice 参数调整说明

适用设备：ELF4 ARM-01 / RK3588，检查日期 2026-12-02。默认启动包装器 `bin/bxi-voice` 使用本目录的 `doubao.json`。配置可能包含云端密钥，不要把整个配置文件公开或粘贴到日志。

## 目录与入口

- `doubao.json`：云端连接、温度报警、音频设备、唤醒词与音色配置。
- `prompts/character_manifest.txt`：UTF-8 人物设定纯文本，直接修改即可，不需要 JSON 引号或转义。
- `../models/kws/keywords_raw.txt`：唤醒词原文与阈值。
- `../models/kws/keywords.txt`：生成的音素文件，程序实际读取；不要在这里直接填写英文单词。
- `../models/kws/pinyin_overrides.txt`：未安装 pypinyin 时的中文发音覆盖表。
- `../scripts/cpu_stress_monitor.py`：CPU 与内存烤机；日志与温度图写入 `~/bxi_archive/stress/`。

## 启动、查看与停止

```bash
cd ~/bxi_ws/bxi_voice
./bin/bxi-voice
```

前台按 Ctrl+C 停止。声卡被程序独占，不能同时运行两个 Voice。用 tmux 持续运行：

```bash
tmux new-session -s bxi-voice -c ~/bxi_ws/bxi_voice './bin/bxi-voice'
tmux attach -t bxi-voice
# Ctrl+B 后 D：退出界面，程序继续运行。
# 停止指定会话里的 Voice：
tmux send-keys -t bxi-voice:0.0 C-c
```

JSON、人物设定、关键词、音色修改后需要重启 Voice；`amixer` 调音量立即生效。

## 人物设定与名称

`doubao.json` 的 `session.dialog` 使用：

```json
"character_manifest_file": "prompts/character_manifest.txt"
```

文件路径相对于 `doubao.json` 所在目录，也支持绝对路径。如果使用 `--session /path/session.json`，则相对于该 session 文件所在目录。加载器启动时读取文件，再把文本作为云端 `character_manifest` 发送；文件路径不会发到服务器。文件缺失、空白、同时配置 inline 文本与文件时会明确报错。旧的 inline `character_manifest` 仍被程序兼容，但本机已迁移到文件。

编辑 `config/prompts/character_manifest.txt` 中的人物背景、名字、说话风格；这不会自动更改本地唤醒词。当前名字是 `seemun`，活动文本默认英语，并包含175cm、60kg、31自由度（腰3、每腿6、每臂7、头2）与双臂合计最大15kg参数；中文参考保存在同目录 `character_manifest.zh-CN.txt`。

## 参数速查

下面是 `doubao.json` 中的参数路径；只改需要的值，不要整段覆盖配置。

| 参数 | 作用与调整方式 | 生效方式 |
| --- | --- | --- |
| `cpu_temperature.alarm_threshold_c` | 摄氏度，严格超过才报警。当前设为 60；省略时程序默认 60。70/80°C 为源码中的更高档分界。 | 重启 |
| 温度采样周期 | 当前固定1秒；位置 `src/main.cpp` 的 `next_temperature_check = now + 1s`。不需要改周期时不要改源码。 | 修改源码需编译 |
| `session.dialog.character_manifest_file` | 人物提示词文件路径。文件文本可直接改，不放在 JSON 内。 | 重启 |
| `session.tts.speaker` | 云端音色。当前 `saturn_zh_male_fengfashaonian_tob`（风发少年）。与模型版本配套。 | 重启 |
| `session.tts.audio_config.loudness_rate` | 云端 TTS 响度，2.0 模型范围 -50～100，默认 0。并非百分比；先调硬件音量，避免多重放大失真。 | 重启 |
| `session.tts.audio_config.speech_rate` | 语速，2.0 模型范围 -50～100，默认 0；值越大越快。 | 重启 |
| `session.dialog.extra.model` | 当前 `2.2.0.0` 为 SC2.0，影响音色与人物字段支持范围。 | 重启 |
| `audio_device.input_device_name` / `output_device_name` | 当前均 `bxi_usb`，PortAudio 按名称子串匹配。USB HK MIC 原生 48 kHz，程序内部 16 kHz，需 ALSA plug 转换。不要直接换成 `hw:3,0`。 | 重启 |
| `wake_word.enabled` | 是否启用本地唤醒词。 | 重启 |
| `wake_word.debug` | `true` 输出 VAD、输入幅度、等待唤醒等诊断。正常使用设 `false`。 | 重启 |
| `wake_word.speaker_idle_timeout_ms` | 当前 6000：唤醒后，播放队列为空且连续这么久未写入扬声器 PCM，就重新等待唤醒。不是“用户说话超时”。 | 重启 |
| `wake_word.flush_wake_preroll` | 检测唤醒后是否补送唤醒前音频，当前 false。 | 重启 |
| `wake_word.model.keywords_file` | 当前 `models/kws/keywords.txt`，路径相对项目工作目录。 | 重启 |
| `wake_word.keywords_threshold` | 全局检测阈值，代码默认 0.25；单词条 `#0.1` 可覆盖它。降低更敏感，也更容易误唤醒。 | 重启 |
| `wake_word.keywords_score` | 全局关键词额外分数，默认 1.0；提高可能增加命中，也可能误唤醒。先保持默认。 | 重启 |
| `audio_keepalive.interval_ms` | 若启用，控制云端静音保活间隔，避免会话空闲释放。 | 重启 |

### 温度阈值示例

```json
"cpu_temperature": {
    "alarm_threshold_c": 60.0
}
```

当前使用60°C。每秒采样，首次超温立即播放三声蜂鸣；高于60°C每20秒、高于70°C每10秒、高于80°C每5秒响一轮。严格高于才进入下一档。分界与间隔在 `src/TemperatureAlarmSchedule.hpp`，详见 `docs/voice_alarm.md`。温度取 CPU/SoC 传感器最高值，不包含 Wi-Fi、GPU、NPU；告警不会替代系统硬件温控。

## 英文唤醒词 see moon

编辑 `models/kws/keywords_raw.txt`：

```text
SEE MOON #0.1 @seemun
```

- 当前只保留英文 `SEE MOON`，检测结果为 seemun；不再使用中文别名。
- `#0.1` 是该词条的检测阈值，降低通常更容易触发，也更容易误唤醒。
- `@seemun` 是检测结果名称，不是发音。
- 英文单词必须存在于 `models/kws/en.phone` 中；中文可在 `pinyin_overrides.txt` 配置发音，如 `西穆恩 x ī m ù ēn`。

生成模型可读的音素文件：

```bash
cd ~/bxi_ws/bxi_voice
bash spawn_keywords.sh
cat models/kws/keywords.txt
```

正确结果：

```text
S IY1 M UW1 N #0.1 @seemun
```

不要把 `SEE MOON` 直接填到 `keywords.txt`，否则会报 `Cannot find ID for token SEE/MOON`。生成后重启 Voice。

## 扬声器与麦克风音量

```bash
# 扬声器，立即生效；将 80% 换成需要的值。
amixer -c MIC sset PCM 80% unmute
# 麦克风采集增益，已验证 30% 可收音。
amixer -c MIC sset Mic 30% cap
# 查看状态。
amixer -c MIC scontents
# 听感合适后保存，使系统恢复声卡状态时使用。
sudo alsactl store MIC
```

这只 HK MIC 模块的 PCM 或 Mic 原始值为 0 时实测无声/输入全零，即使驱动显示 0 dB、on。播放调至 100% 后用户反馈太响或失真，已调至 80%；不要盲目叠加软件增益。若听感失真就调低。

`bin/say.sh` 中 `timeout -s INT 100` 的 **100 是最多运行 100 秒，不是音量**。该脚本会先停止已有 Voice，独占声卡播报文本。

```bash
./bin/say.sh '你好，我是 seemun。'
```

## CPU 与内存烤机

见 `../scripts/README.md`。快速命令：

```bash
cd ~/bxi_ws/bxi_voice
./scripts/cpu_stress_monitor.py --dry-run
./scripts/cpu_stress_monitor.py --memory-percent 60 --reserve-mib 2048
```

当前操作会占用 CPU、内存并升温，可能影响 Voice 的实时响应；Ctrl+C 停止并释放全部负载。温度报警阈值与烤机停止条件是不同概念，脚本不因为超过 Voice 的阈值自动停止。

## 已确认的来源

豆包音色、`speech_rate` / `loudness_rate` 范围和模型对应关系来自 [火山引擎实时语音 API 文档](https://www.volcengine.com/docs/6561/1594356)，2026-12-02 查询。其余路径、默认值及读写行为根据本项目源码和 ELF4 ARM-01 实测。

本地三声蜂鸣的说明与测试命令见 [docs/voice_alarm.md](../docs/voice_alarm.md)。蜂鸣为1kHz、180ms×3、间隔120ms，总长780ms，带短淡入淡出，不依赖云端TTS。
