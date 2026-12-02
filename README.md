# Elf3Doubao

参数入口见 [config/README.md](config/README.md)，包括人物提示词、温度阈值、唤醒词、音量和音色；CPU+内存烤机、TXT 与温度图说明见 [scripts/README.md](scripts/README.md)。
```
sudo apt install libgflags-dev openssl libsndfile1-dev 
# 1. 配置阶段，指定安装到当前目录下的 awsome_release
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=./bxi_voice

# 2. 编译
cmake --build build -j$(nproc)

# 3. 执行安装（部署）
cmake --install build
```


## CPU 温度监测

主程序启动后立即采样，此后每秒读取一次 CPU/SoC 温度传感器最高值（不计 GPU、NPU 和 Wi-Fi）。严格超过阈值时输出 `[CPU温度报警]`，并通过已有扬声器队列播放本地三声「滴滴滴」，不请求云端 TTS。持续超温按当前温度档位每20/10/5秒排队一轮报警；不主动关闭语音或系统。修改配置后需重启。详见 [唤醒词与温度蜂鸣报警](docs/voice_alarm.md)。

`bin/bxi-voice` 默认使用 `config/doubao.json`，在这个 JSON 根对象中配置：

```json
"cpu_temperature": {
    "alarm_threshold_c": 60.0
}
```

单位为摄氏度。当前保留用户设置的 60°C，省略字段时程序默认 60°C；其他 provider 的配置也可添加同一字段。高于60°C每20秒、高于70°C每10秒、高于80°C每5秒重复一轮三声蜂鸣。起报阈值为 `alarm_threshold_c`，分档与间隔见 `src/TemperatureAlarmSchedule.hpp`；采样周期在 `src/main.cpp` 的 `next_temperature_check = now + 1s`。

```bash
cd ~/bxi_ws/bxi_voice
cmake --build build --target bxi-voice -j4
./bin/bxi-voice
```

## CPU 与内存持续满载、实时记录与温度图

`scripts/cpu_stress_monitor.py` 为每个可用 CPU 核启动独立忙循环，并默认申请总内存的 60% 进行写入/读回校验，按当前可用内存至少预留 2048 MiB。每秒显示 CPU、实际内存占用、校验次数、温度和频率，自动写入 TXT/CSV，每 30 秒生成 PNG/SVG 温度—时间图，退出时再次生成。绘图依赖 matplotlib，详见 [scripts/README.md](scripts/README.md)。无需 sudo，不修改调频策略。

```bash
# 只检查硬件接口，不产生负载。
./scripts/cpu_stress_monitor.py --dry-run

# 持续满载，Ctrl+C 会停止脚本和全部负载子进程。
./scripts/cpu_stress_monitor.py
```

需要退出 SSH 后继续运行时，可放入 tmux：

```bash
tmux new-session -s bxi-cpu-burn -c ~/bxi_ws/bxi_voice './scripts/cpu_stress_monitor.py'
# Ctrl+B 后按 D：离开界面并保留烤机。
tmux attach -t bxi-cpu-burn
# 停止指定会话中的烤机：
tmux send-keys -t bxi-cpu-burn:0.0 C-c
```

满载会持续产生热量并占用可用 CPU 时间，可能影响语音或其他程序的响应；脚本没有定时停止或额外温度停机阈值，需主动停止。内核原有温控策略保持生效。

温度读取最小测试：

```bash
g++ -std=c++17 -Wall -Wextra -Werror -Isrc tests/test_cpu_temperature.cpp -o /tmp/bxi-test-cpu-temperature
/tmp/bxi-test-cpu-temperature
```


## 人物设定与唤醒词

人物设定已完整迁到 UTF-8 纯文本 `config/prompts/character_manifest.txt`，包含用户提供的 seemun 名称和背景。`config/doubao.json` 仅保留 `session.dialog.character_manifest_file: "prompts/character_manifest.txt"`，文件路径相对 JSON 所在目录。修改文本后重启，无需编译；完整参数说明见 [config/README.md](config/README.md)。

人物名字为 `seemun`；当前仅使用英文唤醒词 **see moon**，此前中文别名已停用。唤醒词源文件为 `models/kws/keywords_raw.txt`：

```text
SEE MOON #0.1 @seemun
```

`SEE` 和 `MOON` 复用现有英文词典的发音，`@seemun` 指定检测结果名称。执行 `bash spawn_keywords.sh` 后，`models/kws/keywords.txt` 为：

```text
S IY1 M UW1 N #0.1 @seemun
```

保持原有检测阈值 `#0.1`，不需要修改英文词典或重编译。英文 see moon 已有词典发音，不依赖 pypinyin；生成后重新启动程序加载新词。


## USB 声卡无声排查（2026-12-02 实测）

HK MIC（USB ID `ff0f:0001`）的 `PCM Playback Volume` 原始值为 0 时，用户确认原生 48 kHz 立体声测试音和经 ALSA plug 转换的 16 kHz 单声道测试音均无声。将播放值调到 60%（原始值 599/999）后，两条通路的测试音和实际语音播报均由用户确认有声。

该模块驱动把原始值 0 显示为「0% / 0.00 dB / on」，此显示不能作为它实际有声的判据。

```bash
amixer -c MIC sset PCM 80% unmute
sudo alsactl store MIC
```

先前已保存 `/var/lib/alsa/asound.state` 中的 MIC 播放 60% 与 Mic 30% 状态，后续试听将播放实时值改为 80%（100% 用户反馈太响/失真）；满意后再保存。系统已有 `90-alsa-restore.rules` 处理声卡添加时的状态恢复。没有重启或重新插拔验证恢复行为。

语音程序和烤机默认不自动运行。使用上述 tmux 命令启动后，可通过以下命令查看与停止：

```bash
tmux attach -t bxi-voice
# 停止语音程序：
tmux send-keys -t bxi-voice:0.0 C-c
```

## 豆包音色配置（2026-12-02 查询）

当前配置：`config/doubao.json` 的 `session.tts.speaker` 为 `saturn_zh_male_fengfashaonian_tob`（风发少年）。之前磁性男嗓已由用户确认有声。`session.dialog.extra.model` 为 `2.2.0.0`，官方对应 SC2.0。

[火山引擎实时语音 API 官方文档](https://www.volcengine.com/docs/6561/1594356) 给 SC2.0 列出 21 种预设；其规范标识以 `saturn_` 开头。之前旧 `ICL_` 标识实际可出声；当前设备音色为风发少年。以下为官方列表中的常见选项，尚未逐个试听：

| 音色 | SC2.0 speaker 值 |
| --- | --- |
| 温柔文雅（女） | `saturn_zh_female_wenrouwenya_tob` |
| 可爱女生（女） | `saturn_zh_female_keainvsheng_tob` |
| 成熟姐姐（女） | `saturn_zh_female_chengshujiejie_tob` |
| 暖心学姐（女） | `saturn_zh_female_nuanxinxuejie_tob` |
| 磁性男嗓（男） | `saturn_zh_male_cixingnansang_tob` |
| 风发少年（男） | `saturn_zh_male_fengfashaonian_tob` |
| 不羁青年（男） | `saturn_zh_male_bujiqingnian_tob` |
| 成熟总裁（男） | `saturn_zh_male_chengshuzongcai_tob` |

修改 `session.tts.speaker` 后需要重启语音程序。四种精品音色 vv / xiaohe / yunzhou / xiaotian 属于 O 系列，不能将其模型适用范围与 SC2.0 混用；其他音色可用性以所选模型和实际建连合成为准。
