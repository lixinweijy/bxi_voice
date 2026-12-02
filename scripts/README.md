# CPU 与内存烤机及记录

## 用途

`cpu_stress_monitor.py` 在 Linux 上为每个可用 CPU 核创建一个独立忙循环，同时为 RAM 创建匿名内存并循环写入 `0x55` / `0xaa`，读回比较。默认每秒采样温度、CPU 使用率、内存占用和 CPU 频率。

这是 CPU/RAM 压力与固定模式校验测试；不是启动前的全物理内存检测，不会覆盖系统占用的 RAM，也不等同于完整 memtest。

依赖：Python 3、Linux procfs/sysfs、绘图用 matplotlib。ELF4 ARM-01 已安装 matplotlib；其他机器按需安装：

```bash
python3 -m pip install --user matplotlib
```

## 运行

```bash
cd ~/bxi_ws/bxi_voice
# 只检查，既不施压也不创建输出目录。
./scripts/cpu_stress_monitor.py --dry-run
# 持续测试，Ctrl+C 停止并释放全部 CPU/RAM 子进程。
./scripts/cpu_stress_monitor.py
# 测试 5 分钟后自动停止。
./scripts/cpu_stress_monitor.py --duration 300
# 只烤 CPU，关闭内存负载。
./scripts/cpu_stress_monitor.py --memory-percent 0
```

## 参数

| 参数 | 默认 | 用途 |
| --- | --- | --- |
| `--memory-percent` | 60 | 申请总物理内存的这个百分比，允许 0～90；同时受当前 MemAvailable 减去预留量限制，0 关闭 RAM 测试。 |
| `--reserve-mib` | 2048 | 分配前为系统与 Voice 至少预留的可用内存（MiB）。最低允许 256，通常保持 2048 或更高。 |
| `--interval` | 1 | TXT/CSV/终端采样间隔，秒。 |
| `--duration` | 0 | 运行秒数，0 为持续运行，正值到时自动结束。 |
| `--plot-interval` | 30 | PNG/SVG 图刷新间隔，秒；退出时再更新一次。 |
| `--output-dir` | 自动生成 | 本次输出目录，必须是不存在的新目录，避免覆盖历史记录。 |
| `--dry-run` | 关闭 | 只显示负载计划、温度、频率。 |

实际内存申请值为 `min(总内存×百分比, 启动时可用内存−预留量)`。申请不足 64 MiB 时拒绝启动内存测试。持续运行中，若 MemAvailable 低于 `max(256 MiB, 预留量/4)`，会报错并释放负载。CPU 负载使用 nice=10，让正常应用更容易获得 CPU 时间；空闲资源仍会被用满。没有改系统调频、风扇或温控策略。

## TXT、采样表与温度图

默认输出为 `~/bxi_archive/stress/<时间戳>_<主机名>/`：

| 文件 | 内容 |
| --- | --- |
| `stress.txt` | 可直接阅读的逐条时间记录、CPU/逐核使用率、RAM 实际 RSS/申请量、可用 RAM、校验次数与 GiB、温度和各 policy 频率；退出时附总结。 |
| `samples.csv` | 与 TXT 对应的结构化采样，可用 Excel 或 Python 分析；温度与频率的多传感器值保存为 JSON 列。 |
| `temperature.png` | 温度—运行时间折线图，每个 CPU/SoC 温度传感器一条线，黑线为最高值。 |
| `temperature.svg` | 同一图的矢量版本。 |
| `metadata.json` | 主机、内核、时区时间、CPU 列表、申请内存与参数。 |
| `summary.json` | 正常退出/报错状态、持续时间、最高温度、记录数、完成模式校验次数与校验数据量。 |

每条日志立即 flush，每 10 条再 fsync。CPU/SoC 温度不包括 Wi-Fi、GPU、NPU。`RAM_RSS` 是内存测试进程的实际驻留集，可能包含少量解释器开销，不能把虚拟申请量当作已经验证的内存。`passes` 每完成一次整块写入后的读回比较增加 1；一次 0x55 与 0xaa 循环是 2 次。内存不匹配或子进程退出时不会报告通过，而是终止负载并记录 error。

运行中查看：

```bash
tail -f ~/bxi_archive/stress/具体运行目录/stress.txt
```

从 CSV 重新生成图片（即使测试之前被强制中断，也可用现有样本画图）：

```bash
./scripts/plot_stress.py ~/bxi_archive/stress/具体运行目录/samples.csv
```

## tmux 后台持续运行

```bash
tmux new-session -s bxi-cpu-burn -c ~/bxi_ws/bxi_voice './scripts/cpu_stress_monitor.py'
tmux attach -t bxi-cpu-burn
# Ctrl+B 后按 D：离开界面但继续测试。
# 停止测试：
tmux send-keys -t bxi-cpu-burn:0.0 C-c
```

满载会持续升温并占用资源，没有定时参数时需主动停止。不要同时启动多组测试。Ctrl+C / SIGTERM 会释放所有负载子进程并生成最终图；断电或 SIGKILL 无法执行清理及最终生成，已写入的 TXT/CSV 与上次图仍可保留。

## 最小测试

```bash
python3 tests/test_stress_monitor.py
python3 -m py_compile scripts/cpu_stress_monitor.py scripts/plot_stress.py
```

`test_stress_monitor.py` 验证内存申请预算和预留规则，并真实写入小块匿名内存、故意破坏最后一字节，确认读回校验能检出错误。


## 跨设备事件时间标注

运行目录可添加 `plot_events.json`，每项含 `label` 和带时区的 ISO `timestamp`。绘图脚本按 `metadata.json` 的启动时间换算运行秒数，用虚线及文字标注。当前 RK3588 图标出的 Thor 启动点约为第 48 分 53 秒。

```bash
python3 scripts/plot_stress.py ~/bxi_archive/stress/20261202_cpu_ram_105038/samples.csv --output-stem temperature_thor_marked --watch 30
```

生成 `temperature_thor_marked.png` / `.svg`，每30秒刷新；正常烤机结束出现 `summary.json` 后更新最终图并退出。该独立文件名用于避免旧压力进程的原图刷新覆盖标记。如需后台刷新，可将该命令放入独立 tmux 会话 `bxi-stress-plot`；停止刷新器不影响负载，正常停止负载后刷新器最多再运行一个刷新周期。
