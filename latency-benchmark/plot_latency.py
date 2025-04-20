#!/usr/bin/env python3
"""
Plot RT latency histogram from cyclictest CSV output.

Usage:
    python3 plot_latency.py latency_results.csv [--title "My System"]
"""

import sys
import csv
import argparse
import statistics

try:
    import matplotlib.pyplot as plt
    import matplotlib.patches as mpatches
    HAS_MATPLOTLIB = True
except ImportError:
    HAS_MATPLOTLIB = False


def load_csv(path: str) -> tuple[list[int], list[int]]:
    latencies, counts = [], []
    with open(path) as f:
        reader = csv.reader(f)
        for row in reader:
            if len(row) >= 2:
                try:
                    latencies.append(int(row[0]))
                    counts.append(int(row[1]))
                except ValueError:
                    continue
    return latencies, counts


def weighted_stats(latencies: list[int], counts: list[int]) -> dict:
    total = sum(counts)
    if total == 0:
        return {}
    mean = sum(l * c for l, c in zip(latencies, counts)) / total
    variance = sum(c * (l - mean) ** 2
                   for l, c in zip(latencies, counts)) / total

    # Percentiles
    expanded = []
    for lat, cnt in zip(latencies, counts):
        expanded.extend([lat] * min(cnt, 10000))  # cap for memory
    expanded.sort()
    n = len(expanded)

    def pct(p):
        idx = int(n * p / 100)
        return expanded[min(idx, n - 1)]

    return {
        "min": latencies[0],
        "max": latencies[-1],
        "mean": round(mean, 2),
        "stddev": round(variance ** 0.5, 2),
        "p50": pct(50),
        "p95": pct(95),
        "p99": pct(99),
        "p99_9": pct(99.9),
        "total_samples": total,
    }


def print_stats(stats: dict):
    print("━" * 40)
    print(f"  RT Latency Analysis")
    print("━" * 40)
    print(f"  Samples : {stats['total_samples']:,}")
    print(f"  Min     : {stats['min']} µs")
    print(f"  Mean    : {stats['mean']} µs")
    print(f"  StdDev  : {stats['stddev']} µs")
    print(f"  Max     : {stats['max']} µs")
    print(f"  p50     : {stats['p50']} µs")
    print(f"  p95     : {stats['p95']} µs")
    print(f"  p99     : {stats['p99']} µs")
    print(f"  p99.9   : {stats['p99_9']} µs")
    print("━" * 40)


def plot(latencies, counts, stats, title):
    fig, axes = plt.subplots(1, 2, figsize=(14, 5))
    fig.suptitle(title, fontsize=14, fontweight="bold")

    # Left: histogram
    ax = axes[0]
    ax.bar(latencies, counts, width=0.8, color="#2196F3", alpha=0.85,
           label="Sample count")
    ax.axvline(stats["mean"], color="#FF5722", lw=2, label=f"Mean {stats['mean']} µs")
    ax.axvline(stats["p99"], color="#FF9800", lw=1.5, ls="--",
               label=f"p99 {stats['p99']} µs")
    ax.set_xlabel("Latency (µs)")
    ax.set_ylabel("Sample count (log scale)")
    ax.set_yscale("log")
    ax.legend(fontsize=9)
    ax.grid(axis="y", alpha=0.3)

    # Right: cumulative
    ax = axes[1]
    total = sum(counts)
    cumulative = []
    running = 0
    for c in counts:
        running += c
        cumulative.append(running / total * 100)
    ax.plot(latencies, cumulative, color="#4CAF50", lw=2)
    ax.axhline(99.0, color="#FF9800", lw=1, ls="--", label="99%")
    ax.axhline(99.9, color="#F44336", lw=1, ls="--", label="99.9%")
    ax.set_xlabel("Latency (µs)")
    ax.set_ylabel("Cumulative (%)")
    ax.set_ylim(0, 100.5)
    ax.legend(fontsize=9)
    ax.grid(alpha=0.3)

    plt.tight_layout()

    outfile = "latency_plot.png"
    plt.savefig(outfile, dpi=150)
    print(f"Plot saved to: {outfile}")
    plt.show()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("csv_file")
    parser.add_argument("--title", default="RT-PREEMPT Latency Benchmark")
    args = parser.parse_args()

    latencies, counts = load_csv(args.csv_file)
    if not latencies:
        print("No data found in CSV.")
        sys.exit(1)

    stats = weighted_stats(latencies, counts)
    print_stats(stats)

    if HAS_MATPLOTLIB:
        plot(latencies, counts, stats, args.title)
    else:
        print("matplotlib not available — install with: pip install matplotlib")


if __name__ == "__main__":
    main()
