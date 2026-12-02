#!/usr/bin/env python3
import ctypes
import importlib.util
import mmap
import json
import tempfile
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('stress', Path(__file__).resolve().parents[1] / 'scripts/cpu_stress_monitor.py')
stress = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stress)


class StressTests(unittest.TestCase):
    def test_memory_budget_reserves_system_ram(self):
        mib = stress.MIB
        self.assertEqual(stress.memory_target(16000*mib, 12000*mib, 60, 2048*mib), 9600*mib)
        self.assertEqual(stress.memory_target(16000*mib, 4000*mib, 60, 2048*mib), 1952*mib)
        self.assertEqual(stress.memory_target(16000*mib, 1000*mib, 0, 2048*mib), 0)
        for percent, available in [(60, 1000*mib), (-1, 12000*mib), (91, 12000*mib), (float('nan'), 12000*mib)]:
            with self.assertRaises(ValueError):
                stress.memory_target(16000*mib, available, percent, 2048*mib)

    def test_memory_verification_detects_corruption(self):
        libc = stress.libc_memory()
        size = 5 * stress.MIB + 7  # Exercise both full chunks and the final partial chunk.
        with mmap.mmap(-1, size) as region:
            address = ctypes.addressof(ctypes.c_char.from_buffer(region))
            for value in (0x55, 0xAA):
                libc.memset(address, value, size)
                stress.verify_pattern(libc, address, size, value)
            region[-1] = 0
            with self.assertRaisesRegex(RuntimeError, 'memory pattern mismatch'):
                stress.verify_pattern(libc, address, size, 0xAA)


class PlotEventTests(unittest.TestCase):
    def test_timezone_alignment_range_fallback_and_validation(self):
        plot_spec = importlib.util.spec_from_file_location('plot_stress',
            Path(__file__).resolve().parents[1] / 'scripts/plot_stress.py')
        plot = importlib.util.module_from_spec(plot_spec)
        plot_spec.loader.exec_module(plot)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            samples = root / 'samples.csv'
            rows = [{'timestamp': '2026-12-02T10:00:05+08:00', 'elapsed_s': '5'},
                    {'timestamp': '2026-12-02T10:01:00+08:00', 'elapsed_s': '60'}]
            self.assertEqual(plot.event_markers(samples, rows), [])
            (root / 'metadata.json').write_text(json.dumps({'started_at': '2026-12-02T10:00:00+08:00'}))
            events = [{'timestamp': '2026-12-02T02:00:30+00:00', 'label': 'Thor start'},
                      {'timestamp': '2026-12-02T01:59:59+00:00', 'label': 'before'},
                      {'timestamp': '2026-12-02T02:01:01+00:00', 'label': 'after'}]
            (root / 'plot_events.json').write_text(json.dumps(events))
            self.assertEqual(plot.event_markers(samples, rows), [(30.0, 'Thor start')])
            (root / 'metadata.json').unlink()
            self.assertEqual(plot.event_markers(samples, rows), [(30.0, 'Thor start')])
            events[0]['timestamp'] = '2026-12-02T02:00:30'
            (root / 'plot_events.json').write_text(json.dumps(events))
            with self.assertRaisesRegex(ValueError, 'timezone'):
                plot.event_markers(samples, rows)


if __name__ == '__main__':
    unittest.main()
