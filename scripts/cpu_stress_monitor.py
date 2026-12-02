#!/usr/bin/env python3
"""Stress CPU and RAM, verify memory patterns, and save telemetry plus a temperature plot."""

import argparse
import csv
import ctypes
import fcntl
from datetime import datetime
import json
import math
import mmap
import multiprocessing as mp
import os
from pathlib import Path
import platform
import signal
import threading
import tempfile
import time

MIB = 1024 * 1024


def temperatures():
    result = {}
    for zone in sorted(Path('/sys/class/thermal').glob('thermal_zone*')):
        try:
            name = (zone / 'type').read_text().strip()
            if name == 'soc-thermal' or any(s in name for s in ('cpu', 'bigcore', 'littlecore')):
                result[name] = int((zone / 'temp').read_text()) / 1000
        except (OSError, ValueError):
            continue
    return result


def frequencies():
    result = {}
    for policy in sorted(Path('/sys/devices/system/cpu/cpufreq').glob('policy*')):
        for name in ('cpuinfo_cur_freq', 'scaling_cur_freq'):
            try:
                result[policy.name] = int((policy / name).read_text()) / 1000
                break
            except (OSError, ValueError):
                continue
    return result


def memory_info():
    return {parts[0].rstrip(':'): int(parts[1]) * 1024
            for line in Path('/proc/meminfo').read_text().splitlines()
            if len(parts := line.split()) >= 3 and parts[2] == 'kB'}


def memory_target(total, available, percent, reserve):
    if not math.isfinite(percent) or not 0 <= percent <= 90 or reserve < 256 * MIB:
        raise ValueError('memory percent must be 0..90; reserve must be at least 256 MiB')
    if percent == 0:
        return 0
    target = int(min(total * percent / 100, available - reserve)) // MIB * MIB
    if target < 64 * MIB:
        raise ValueError('not enough available RAM after reserving system memory')
    return target


def cpu_times(cpus):
    result = {}
    for line in Path('/proc/stat').read_text().splitlines():
        fields = line.split()
        if not fields or not fields[0].startswith('cpu'):
            continue
        index = fields[0][3:]
        if index.isdigit() and int(index) in cpus:
            values = list(map(int, fields[1:9]))
            result[int(index)] = (sum(values), values[3] + values[4])
    return result


def worker_signals():
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    signal.signal(signal.SIGTERM, signal.SIG_DFL)
    os.nice(10)


def burn(cpu):
    worker_signals()
    os.sched_setaffinity(0, {cpu})
    value = 1
    while True:
        value = (value * 1664525 + 1013904223) & 0xFFFFFFFF


def libc_memory():
    libc = ctypes.CDLL(None)
    libc.memset.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_size_t]
    libc.memset.restype = ctypes.c_void_p
    libc.memcmp.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t]
    libc.memcmp.restype = ctypes.c_int
    return libc


def verify_pattern(libc, address, size, value, verified=None):
    block = min(size, 4 * MIB)
    pattern = ctypes.create_string_buffer(bytes([value]) * block)
    for offset in range(0, size, block):
        count = min(block, size - offset)
        if libc.memcmp(address + offset, pattern, count) != 0:
            raise RuntimeError(f'memory pattern mismatch: offset={offset} expected=0x{value:02x}')
        if verified is not None:
            verified.value += count


def memory_burn(size, passes, verified):
    worker_signals()
    libc = libc_memory()
    with mmap.mmap(-1, size) as region:
        address = ctypes.addressof(ctypes.c_char.from_buffer(region))
        while True:
            for value in (0x55, 0xAA):
                # Touch the entire allocation before reading it back, beyond CPU cache size.
                for offset in range(0, size, 4 * MIB):
                    libc.memset(address + offset, value, min(4 * MIB, size - offset))
                verify_pattern(libc, address, size, value, verified)
                passes.value += 1


def rss_bytes(pid):
    try:
        for line in (Path('/proc') / str(pid) / 'status').read_text().splitlines():
            if line.startswith('VmRSS:'):
                return int(line.split()[1]) * 1024
    except FileNotFoundError:
        pass
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--interval', type=float, default=1.0, help='telemetry interval, seconds')
    parser.add_argument('--memory-percent', type=float, default=60, help='RAM allocation as percent of total; 0 disables RAM test')
    parser.add_argument('--reserve-mib', type=int, default=2048, help='RAM reserved for system and Voice')
    parser.add_argument('--duration', type=float, default=0, help='seconds; 0 runs until Ctrl+C')
    parser.add_argument('--plot-interval', type=float, default=30, help='refresh PNG/SVG every N seconds')
    parser.add_argument('--output-dir', type=Path, help='new directory for this run; must not exist')
    parser.add_argument('--dry-run', action='store_true', help='show allocation plan without starting load')
    args = parser.parse_args()
    for name, value in [('interval', args.interval), ('plot-interval', args.plot_interval)]:
        if not math.isfinite(value) or value <= 0:
            parser.error(f'--{name} must be positive and finite')
    if not math.isfinite(args.duration) or args.duration < 0:
        parser.error('--duration must be nonnegative and finite')
    if platform.system() != 'Linux' or not hasattr(os, 'sched_getaffinity'):
        parser.error('requires Linux CPU affinity, procfs, and sysfs')
    run_lock = None
    if not args.dry_run:
        run_lock = open(Path(tempfile.gettempdir()) / f'bxi-stress-{os.getuid()}.lock', 'a')
        try:
            fcntl.flock(run_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            parser.error('another CPU/RAM stress test is already running for this user')
    mem = memory_info()
    try:
        target = memory_target(mem['MemTotal'], mem['MemAvailable'], args.memory_percent, args.reserve_mib * MIB)
    except ValueError as error:
        parser.error(str(error))
    readings = temperatures()
    if not readings:
        parser.error('no readable CPU/SoC temperature sensor; load not started')
    cpus = sorted(os.sched_getaffinity(0))
    print(f'Host={platform.node()} Arch={platform.machine()} CPUs={cpus}', flush=True)
    print(f'RAM target={target / MIB:.0f}MiB reserve={args.reserve_mib}MiB available={mem["MemAvailable"] / MIB:.0f}MiB', flush=True)
    print('CPU temperatures:', readings, 'frequencies MHz:', frequencies(), flush=True)
    if args.dry_run:
        return
    from plot_stress import render_plot
    # Fail before launching load if the plotting dependency is unavailable.
    import matplotlib
    matplotlib.use('Agg')
    output = args.output_dir or Path.home() / 'bxi_archive/stress' / (datetime.now().strftime('%Y%m%d_%H%M%S_%f') + '_' + platform.node())
    output.mkdir(parents=True, exist_ok=False)
    metadata = dict(host=platform.node(), architecture=platform.machine(), kernel=platform.release(),
                    started_at=datetime.now().astimezone().isoformat(), cpus=cpus,
                    memory_target_bytes=target, reserve_mib=args.reserve_mib, interval_s=args.interval,
                    duration_s=args.duration, memory_patterns=['0x55', '0xaa'])
    (output / 'metadata.json').write_text(json.dumps(metadata, indent=2))
    stop = threading.Event()
    signal.signal(signal.SIGINT, lambda *_: stop.set())
    signal.signal(signal.SIGTERM, lambda *_: stop.set())
    workers = []
    # One writer, aligned 64-bit counters; no lock can be stranded when a worker is stopped.
    passes, verified = mp.RawValue('Q', 0), mp.RawValue('Q', 0)
    memory_worker = None
    start = time.monotonic()
    maximum = max(readings.values())
    samples = 0
    status = 'stopped'
    next_plot = start + args.plot_interval
    previous = cpu_times(cpus)
    fields = ['timestamp', 'elapsed_s', 'cpu_percent', 'per_core_percent', 'memory_used_mib',
              'memory_available_mib', 'memory_load_rss_mib', 'memory_target_mib', 'memory_passes',
              'memory_verified_gib', 'max_temp_c', 'temperatures_json', 'frequencies_mhz_json']
    with (output / 'stress.txt').open('w', buffering=1) as txt, (output / 'samples.csv').open('w', newline='', buffering=1) as data:
        def report(message):
            print(message, flush=True)
            txt.write(message + '\n')
        writer = csv.DictWriter(data, fieldnames=fields)
        writer.writeheader()
        report('RUN ' + json.dumps(metadata, ensure_ascii=False))
        report('OUTPUT ' + str(output))
        try:
            for cpu in cpus:
                worker = mp.Process(target=burn, args=(cpu,))
                worker.start()
                workers.append(worker)
            if target:
                memory_worker = mp.Process(target=memory_burn, args=(target, passes, verified))
                memory_worker.start()
                workers.append(memory_worker)
            metadata['worker_pids'] = [worker.pid for worker in workers]
            (output / 'metadata.json').write_text(json.dumps(metadata, indent=2))
            while not stop.is_set():
                elapsed = time.monotonic() - start
                if args.duration and elapsed >= args.duration:
                    status = 'completed'
                    break
                wait = min(args.interval, args.duration - elapsed) if args.duration else args.interval
                if stop.wait(wait):
                    break
                if not all(worker.is_alive() for worker in workers):
                    raise RuntimeError('stress worker exited; memory mismatch, allocation failure, or worker error (see terminal)')
                after = cpu_times(cpus)
                usage = []
                for cpu in cpus:
                    total = after[cpu][0] - previous[cpu][0]
                    idle = after[cpu][1] - previous[cpu][1]
                    usage.append(100 * (total - idle) / total if total else 0)
                previous = after
                readings = temperatures()
                if not readings:
                    raise RuntimeError('CPU temperature sensors became unavailable')
                mem = memory_info()
                maximum = max(maximum, max(readings.values()))
                elapsed = time.monotonic() - start
                rates = frequencies()
                row = dict(timestamp=datetime.now().astimezone().isoformat(timespec='seconds'),
                           elapsed_s=round(elapsed, 3), cpu_percent=round(sum(usage) / len(usage), 2),
                           per_core_percent=json.dumps([round(v, 1) for v in usage]),
                           memory_used_mib=round((mem['MemTotal'] - mem['MemAvailable']) / MIB, 1),
                           memory_available_mib=round(mem['MemAvailable'] / MIB, 1),
                           memory_load_rss_mib=round(rss_bytes(memory_worker.pid) / MIB, 1) if memory_worker else 0,
                           memory_target_mib=target // MIB, memory_passes=passes.value,
                           memory_verified_gib=round(verified.value / (1024 ** 3), 3),
                           max_temp_c=max(readings.values()), temperatures_json=json.dumps(readings),
                           frequencies_mhz_json=json.dumps(rates))
                writer.writerow(row)
                samples += 1
                report(f'{row["timestamp"]} t={elapsed:.1f}s CPU={row["cpu_percent"]:.1f}% '
                       f'per-core={"/".join(f"{v:.0f}%" for v in usage)} '
                       f'RAM_RSS={row["memory_load_rss_mib"]:.0f}/{target / MIB:.0f}MiB '
                       f'RAM_available={row["memory_available_mib"]:.0f}MiB passes={passes.value} '
                       f'verified={row["memory_verified_gib"]:.2f}GiB MAX={row["max_temp_c"]:.1f}C '
                       + ' '.join(f'{k}={v:.0f}MHz' for k, v in rates.items()) + ' '
                       + ' '.join(f'{k}={v:.1f}C' for k, v in readings.items()))
                if target and mem['MemAvailable'] < max(256 * MIB, args.reserve_mib * MIB / 4):
                    raise RuntimeError('system available memory fell below reserve guard; stopping load')
                if samples % 10 == 0:
                    os.fsync(data.fileno())
                    os.fsync(txt.fileno())
                if time.monotonic() >= next_plot:
                    render_plot(output / 'samples.csv', output)
                    next_plot = time.monotonic() + args.plot_interval
        except BaseException as error:
            status = 'error'
            report('ERROR ' + repr(error))
            raise
        finally:
            for worker in workers:
                if worker.is_alive():
                    worker.terminate()
            for worker in workers:
                worker.join(timeout=2)
                if worker.is_alive():
                    worker.kill()
                    worker.join()
            summary = dict(status=status, elapsed_s=round(time.monotonic() - start, 2), samples=samples,
                           maximum_temperature_c=maximum, memory_passes=passes.value,
                           memory_verified_gib=round(verified.value / 1024 ** 3, 3),
                           memory_target_mib=target // MIB)
            (output / 'summary.json').write_text(json.dumps(summary, indent=2))
            report('SUMMARY ' + json.dumps(summary))
            report('Stopped all CPU/RAM workers.')
            data.flush()
            if samples:
                render_plot(output / 'samples.csv', output)


if __name__ == '__main__':
    main()
