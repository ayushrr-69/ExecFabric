#!/usr/bin/env python3
"""Generate simple, deterministic SVG charts from gRPC benchmark CSV data."""

import argparse
import csv
import statistics
from pathlib import Path

WIDTH, HEIGHT = 860, 500
LEFT, TOP, PLOT_W, PLOT_H = 90, 60, 700, 330
COLORS = ["#1769aa", "#d97706", "#15803d", "#a21caf"]


def esc(value):
    return (str(value).replace("&", "&amp;").replace("<", "&lt;")
            .replace(">", "&gt;").replace('"', "&quot;"))


def chart(title, ylabel, series, output):
    maximum = max((value for points in series.values() for _, value in points), default=1)
    maximum = maximum * 1.12 if maximum else 1
    lines = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" height="{HEIGHT}" viewBox="0 0 {WIDTH} {HEIGHT}">',
             '<rect width="100%" height="100%" fill="#ffffff"/>',
             f'<text x="{WIDTH/2}" y="32" text-anchor="middle" font-family="sans-serif" font-size="21" font-weight="600">{esc(title)}</text>']
    for tick in range(6):
        y = TOP + PLOT_H - PLOT_H * tick / 5
        value = maximum * tick / 5
        lines += [f'<line x1="{LEFT}" y1="{y:.1f}" x2="{LEFT+PLOT_W}" y2="{y:.1f}" stroke="#e5e7eb"/>',
                  f'<text x="{LEFT-12}" y="{y+4:.1f}" text-anchor="end" font-family="sans-serif" font-size="12">{value:.2f}</text>']
    lines += [f'<line x1="{LEFT}" y1="{TOP}" x2="{LEFT}" y2="{TOP+PLOT_H}" stroke="#374151"/>',
              f'<line x1="{LEFT}" y1="{TOP+PLOT_H}" x2="{LEFT+PLOT_W}" y2="{TOP+PLOT_H}" stroke="#374151"/>',
              f'<text x="24" y="{TOP+PLOT_H/2}" transform="rotate(-90 24 {TOP+PLOT_H/2})" text-anchor="middle" font-family="sans-serif" font-size="14">{esc(ylabel)}</text>']
    for index, worker_count in enumerate((1, 2, 4)):
        x = LEFT + PLOT_W * index / 2
        lines.append(f'<text x="{x:.1f}" y="{TOP+PLOT_H+25}" text-anchor="middle" font-family="sans-serif" font-size="13">{worker_count} workers</text>')
    for series_index, (label, points) in enumerate(series.items()):
        color = COLORS[series_index % len(COLORS)]
        coords = []
        for workers, value in points:
            x = LEFT + PLOT_W * ((1, 2, 4).index(workers)) / 2
            y = TOP + PLOT_H - (value / maximum) * PLOT_H
            coords.append(f"{x:.1f},{y:.1f}")
            lines.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="4" fill="{color}"/>')
        if len(coords) > 1:
            lines.append(f'<polyline points="{" ".join(coords)}" fill="none" stroke="{color}" stroke-width="2"/>')
        legend_y = TOP + PLOT_H + 58 + (series_index // 2) * 24
        legend_x = LEFT + (series_index % 2) * 350
        lines += [f'<line x1="{legend_x}" y1="{legend_y-4}" x2="{legend_x+22}" y2="{legend_y-4}" stroke="{color}" stroke-width="3"/>',
                  f'<text x="{legend_x+30}" y="{legend_y}" font-family="sans-serif" font-size="12">{esc(label)}</text>']
    lines.append('</svg>')
    Path(output).write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True)
    parser.add_argument("--output-dir", default="assets")
    parser.add_argument("--tasks", type=int, default=1000)
    args = parser.parse_args()
    rows = list(csv.DictReader(Path(args.input).open(newline="", encoding="utf-8")))
    groups = {}
    for row in rows:
        key = (row["handler"], int(row["tasks"]), int(row["capacity_per_worker"]), int(row["workers"]))
        groups.setdefault(key, []).append(row)
    workers = (1, 2, 4)
    metrics = {
        "throughput": ("Successful completion throughput", "Tasks per second", "completion_tasks_per_second"),
        "latency": ("End-to-end latency p95", "Milliseconds", "latency_p95_ms"),
        "speedup": ("Relative completion throughput", "Speedup vs one worker", None),
    }
    output_dir = Path(args.output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    for filename, (title, ylabel, field) in metrics.items():
        series = {}
        for handler in sorted({key[0] for key in groups}):
            for capacity in sorted({key[2] for key in groups}):
                values = []
                baseline = None
                for worker_count in workers:
                    samples = groups.get((handler, args.tasks, capacity, worker_count), [])
                    if not samples:
                        continue
                    metric = "completion_tasks_per_second" if filename == "speedup" else field
                    median = statistics.median(float(sample[metric]) for sample in samples)
                    if worker_count == 1:
                        baseline = median
                    if filename != "speedup" or baseline is not None:
                        value = median / baseline if filename == "speedup" and baseline else median
                        values.append((worker_count, value))
                if values:
                    series[f"{handler}, capacity {capacity}"] = values
        chart(title + f" ({args.tasks} tasks/trial)", ylabel, series, output_dir / f"benchmark-{filename}.svg")


if __name__ == "__main__":
    main()
