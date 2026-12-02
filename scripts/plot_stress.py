#!/usr/bin/env python3
"""Render a logged stress run to standalone temperature-versus-time PNG and SVG."""

import argparse
import csv
from datetime import datetime, timedelta
import json
import math
from pathlib import Path
import time


def event_markers(samples, rows):
    directory = Path(samples).parent
    events_file = directory / 'plot_events.json'
    if not events_file.exists():
        return []
    metadata_file = directory / 'metadata.json'
    if metadata_file.exists():
        started = datetime.fromisoformat(json.loads(metadata_file.read_text())['started_at'])
    else:
        started = datetime.fromisoformat(rows[0]['timestamp']) - timedelta(seconds=float(rows[0]['elapsed_s']))
    if started.utcoffset() is None:
        raise ValueError('run start must include a timezone')
    result = []
    for event in json.loads(events_file.read_text()):
        stamp = datetime.fromisoformat(event['timestamp'])
        if stamp.utcoffset() is None:
            raise ValueError('event timestamp must include a timezone')
        seconds = (stamp - started).total_seconds()
        if 0 <= seconds <= float(rows[-1]['elapsed_s']):
            result.append((seconds, event['label']))
    return result


def render_plot(samples, output, output_stem='temperature'):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt

    with Path(samples).open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    if not rows:
        raise ValueError('no samples to plot')
    seconds = [float(row['elapsed_s']) for row in rows]
    readings = [json.loads(row['temperatures_json']) for row in rows]
    fig, ax = plt.subplots(figsize=(10.5, 5.3), layout='constrained')
    for name in sorted({key for entry in readings for key in entry}):
        ax.plot(seconds, [entry.get(name, float('nan')) for entry in readings], label=name, linewidth=1.2, alpha=.8)
    ax.plot(seconds, [float(row['max_temp_c']) for row in rows], label='CPU/SoC maximum', color='#111111', linewidth=2)
    for elapsed, label in event_markers(samples, rows):
        ax.axvline(elapsed, color='#bb3e03', linestyle='--', linewidth=1.8)
        minutes, remainder = divmod(round(elapsed), 60)
        ax.annotate(f'{label}\nRK elapsed: {minutes}m {remainder:02d}s',
                    xy=(elapsed, 1), xycoords=('data', 'axes fraction'),
                    xytext=(-10, -10), textcoords='offset points',
                    ha='right', va='top', fontsize=9, color='#9b3000',
                    bbox=dict(boxstyle='round,pad=0.4', facecolor='white',
                              edgecolor='#bb3e03', alpha=.95))
    ax.set(xlabel='Elapsed time (seconds)', ylabel='Temperature (°C)', title='CPU and RAM stress test — temperature over time')
    ax.grid(alpha=.22)
    ax.legend(loc='best', fontsize=8)
    ax.text(0.01, .02, 'Started: ' + rows[0]['timestamp'], transform=ax.transAxes, fontsize=8)
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    try:
        for extension in ('png', 'svg'):
            final = output / (output_stem + '.' + extension)
            temporary = output / ('.' + output_stem + '.tmp.' + extension)
            fig.savefig(temporary, format=extension, dpi=160)
            temporary.replace(final)
    finally:
        plt.close(fig)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('samples', type=Path, help='samples.csv from the stress test')
    parser.add_argument('--output-dir', type=Path, help='defaults to the CSV parent directory')
    parser.add_argument('--output-stem', default='temperature', help='output filename without extension')
    parser.add_argument('--watch', type=float, default=0, help='refresh every N seconds; 0 renders once')
    args = parser.parse_args()
    if not math.isfinite(args.watch) or args.watch < 0:
        parser.error('--watch must be nonnegative and finite')
    if not args.output_stem or Path(args.output_stem).name != args.output_stem:
        parser.error('--output-stem must be a filename without a directory')
    try:
        while True:
            render_plot(args.samples, args.output_dir or args.samples.parent, args.output_stem)
            if not args.watch or (args.samples.parent / 'summary.json').exists():
                break
            time.sleep(args.watch)
    except KeyboardInterrupt:
        pass
