#!/usr/bin/env python3
"""Plot benchmark runtime and OpenMP scaling from traffic_benchmark CSV output."""

import argparse
import csv
from collections import defaultdict
from pathlib import Path


def load_timings(path):
    timings = defaultdict(list)
    with path.open(newline="", encoding="utf-8-sig") as source:
        for row in csv.DictReader(source):
            key = (
                row["scenario"],
                int(row["grid_size"]),
                row["mode"],
                int(row["threads"]),
            )
            timings[key].append(float(row["elapsed_ms"]))
    if not timings:
        raise SystemExit("The benchmark CSV contains no data rows.")
    return {key: sum(values) / len(values) for key, values in timings.items()}


def select_scenario(scenarios, requested):
    if requested:
        if requested not in scenarios:
            raise SystemExit(f"Scenario not found in benchmark CSV: {requested}")
        return requested
    preferred = "Giờ cao điểm"
    return preferred if preferred in scenarios else sorted(scenarios)[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv_file", type=Path, help="CSV written by traffic_benchmark")
    parser.add_argument(
        "--view",
        choices=("scenario-comparison", "scenario-speedup", "thread-scaling", "grid-scaling"),
        default="scenario-comparison",
    )
    parser.add_argument("--scenario", help="Scenario name for scaling plots")
    parser.add_argument("--grid-size", type=int, default=500)
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()

    timings = load_timings(args.csv_file)
    scenarios = {key[0] for key in timings}
    try:
        import matplotlib.pyplot as plt
    except ImportError as error:
        raise SystemExit(
            "Plotting requires matplotlib; install it with: python -m pip install matplotlib"
        ) from error

    if args.view in ("scenario-comparison", "scenario-speedup"):
        available = sorted(
            scenario for scenario, size, mode, threads in timings
            if size == args.grid_size and mode == "openmp" and threads == args.threads
        )
        if not available:
            raise SystemExit(
                f"No OpenMP rows for grid {args.grid_size} and {args.threads} threads."
            )
        labels = []
        sequential = []
        openmp = []
        for scenario in available:
            seq_key = (scenario, args.grid_size, "sequential", 1)
            omp_key = (scenario, args.grid_size, "openmp", args.threads)
            if seq_key not in timings or omp_key not in timings:
                raise SystemExit(f"Missing sequential/OpenMP pair for scenario: {scenario}")
            labels.append(scenario)
            sequential.append(timings[seq_key])
            openmp.append(timings[omp_key])
        positions = list(range(len(labels)))
        width = 0.36
        if args.view == "scenario-comparison":
            plt.bar([position - width / 2 for position in positions], sequential,
                    width, label="Tuần tự", color="#4385c5")
            plt.bar([position + width / 2 for position in positions], openmp,
                    width, label=f"OpenMP {args.threads} luồng", color="#e18b42")
            plt.ylabel("Thời gian trung bình (ms)")
            plt.title(f"So sánh chế độ mô phỏng — lưới {args.grid_size}×{args.grid_size}")
            plt.xticks(positions, labels, rotation=15, ha="right")
            plt.legend()
        else:
            speedups = [seq / omp for seq, omp in zip(sequential, openmp)]
            efficiencies = [speedup / args.threads * 100 for speedup in speedups]
            speedup_axis = plt.gca()
            efficiency_axis = speedup_axis.twinx()
            speedup_axis.bar(positions, speedups, width=0.55,
                             label="Speedup", color="#4385c5")
            efficiency_axis.plot(positions, efficiencies, marker="o",
                                 label="Hiệu suất (%)", color="#4b9b68")
            speedup_axis.axhline(1.0, color="#555555", linewidth=1, linestyle="--")
            speedup_axis.set_ylabel("Speedup")
            efficiency_axis.set_ylabel("Hiệu suất song song (%)")
            speedup_axis.set_title(
                f"Speedup và hiệu suất OpenMP {args.threads} luồng — "
                f"lưới {args.grid_size}×{args.grid_size}"
            )
            lines, legend_labels = speedup_axis.get_legend_handles_labels()
            efficiency_lines, efficiency_labels = efficiency_axis.get_legend_handles_labels()
            speedup_axis.legend(lines + efficiency_lines,
                                legend_labels + efficiency_labels,
                                loc="best")
            speedup_axis.set_xticks(positions, labels, rotation=15, ha="right")
    elif args.view == "thread-scaling":
        scenario = select_scenario(scenarios, args.scenario)
        sizes = sorted(size for name, size, mode, threads in timings
                       if name == scenario and mode == "openmp")
        if args.grid_size not in sizes:
            raise SystemExit(f"No OpenMP measurements for grid size {args.grid_size}.")
        baseline_key = (scenario, args.grid_size, "sequential", 1)
        if baseline_key not in timings:
            raise SystemExit("Missing sequential baseline for selected scenario/grid.")
        thread_counts = sorted(
            threads for name, size, mode, threads in timings
            if name == scenario and size == args.grid_size and mode == "openmp"
        )
        runtimes = [timings[(scenario, args.grid_size, "openmp", count)]
                    for count in thread_counts]
        speedups = [timings[baseline_key] / runtime for runtime in runtimes]
        efficiencies = [speedup / count * 100
                        for speedup, count in zip(speedups, thread_counts)]
        figure, axes = plt.subplots(1, 3, figsize=(13, 4))
        series = (
            (runtimes, "Thời gian trung bình (ms)", "Thời gian"),
            (speedups, "Speedup", "Speedup"),
            (efficiencies, "Hiệu suất song song (%)", "Hiệu suất"),
        )
        for axis, (values, ylabel, title) in zip(axes, series):
            axis.plot(thread_counts, values, marker="o")
            axis.set_xlabel("Số luồng")
            axis.set_ylabel(ylabel)
            axis.set_title(title)
            axis.set_xticks(thread_counts)
            axis.grid(True, alpha=0.25)
        figure.suptitle(
            f"Ảnh hưởng số luồng — {scenario}, lưới {args.grid_size}×{args.grid_size}"
        )
    else:
        scenario = select_scenario(scenarios, args.scenario)
        available = sorted(
            size for name, size, mode, threads in timings
            if name == scenario and mode == "openmp" and threads == args.threads
        )
        if not available:
            raise SystemExit(
                f"No OpenMP rows for scenario {scenario} and {args.threads} threads."
            )
        sequential = []
        openmp = []
        for size in available:
            seq_key = (scenario, size, "sequential", 1)
            omp_key = (scenario, size, "openmp", args.threads)
            if seq_key not in timings:
                raise SystemExit(f"Missing sequential baseline for grid size {size}.")
            sequential.append(timings[seq_key])
            openmp.append(timings[omp_key])
        plt.plot(available, sequential, marker="o", label="Tuần tự", color="#4385c5")
        plt.plot(available, openmp, marker="s", label=f"OpenMP {args.threads} luồng",
                 color="#e18b42")
        plt.xlabel("Kích thước lưới mỗi cạnh")
        plt.ylabel("Thời gian trung bình (ms)")
        plt.title(f"Khả năng mở rộng theo kích thước — {scenario}")
        plt.legend()

    plt.tight_layout()
    output = args.output or Path("results") / f"{args.view}.png"
    output.parent.mkdir(parents=True, exist_ok=True)
    plt.savefig(output, dpi=160)
    print(f"Saved plot to {output}")


if __name__ == "__main__":
    main()
