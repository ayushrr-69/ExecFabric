#!/usr/bin/env python3
"""Run the persistent gRPC benchmark client across an isolated Compose matrix."""

import argparse
import csv
import json
import os
import platform
import statistics
import subprocess
import time
import uuid
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--task-counts", default="100,500,1000")
    parser.add_argument("--workers", default="1,2,4")
    parser.add_argument("--capacities", default="1,4")
    parser.add_argument("--workloads", default="benchmark_delay,cpu_bound")
    parser.add_argument("--trials", type=int, default=5)
    parser.add_argument("--output-dir")
    args = parser.parse_args()
    if args.trials < 1:
        parser.error("--trials must be positive")

    project = "ef-grpc-bench-" + uuid.uuid4().hex[:8]
    env = os.environ.copy()
    env["LEASE_DURATION_MS"] = "60000"
    compose = ["docker", "compose", "-f", "compose.yaml", "-p", project]

    def run(command, *, check=True, timeout=900):
        result = subprocess.run(command, cwd=ROOT, env=env, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                check=False, timeout=timeout)
        if check and result.returncode:
            raise RuntimeError(f"command failed ({result.returncode}): {' '.join(command)}\n{result.stdout}")
        return result

    sha = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    docker_version = run(["docker", "--version"], check=False).stdout.strip()
    compose_version = run(["docker", "compose", "version"], check=False).stdout.strip()
    daemon_info = run(["docker", "info", "--format",
                       "engine={{.ServerVersion}} os={{.OSType}} cpus={{.NCPU}} memory_bytes={{.MemTotal}}"],
                      check=False).stdout.strip()
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    output = Path(args.output_dir) if args.output_dir else ROOT / "benchmarks" / "results" / f"{stamp}-{sha[:7]}-local"
    if not output.is_absolute():
        output = ROOT / output
    output.mkdir(parents=True, exist_ok=False)

    metadata = {
        "commit": sha,
        "measured_at_utc": datetime.now(timezone.utc).isoformat(),
        "platform": platform.platform(),
        "python": platform.python_version(),
        "machine": platform.machine(),
        "processor": platform.processor(),
        "logical_cpus": os.cpu_count(),
        "memory_bytes": next((int(line.split()[1]) * 1024 for line in Path("/proc/meminfo").read_text().splitlines()
                              if line.startswith("MemTotal:")), None),
        "docker_client": docker_version,
        "docker_compose": compose_version,
        "docker_daemon": daemon_info,
        "build": "Ubuntu 22.04 Docker build stage; GCC 11.4.0; CMake 3.22.1; Release",
        "methods": "One long-lived gRPC channel/stub per trial; serial SubmitTask RPCs then GetTask polling over the same channel. Per-task latency includes submission, queueing, execution, reporting, and polling. Each trial starts one client process in the coordinator container; no per-task CLI or Compose exec is used.",
        "task_counts": list(map(int, args.task_counts.split(","))),
        "workers": list(map(int, args.workers.split(","))),
        "capacities_per_worker": list(map(int, args.capacities.split(","))),
        "workloads": args.workloads.split(","),
        "trials_per_configuration": args.trials,
        "workload_definitions": {
            "benchmark_delay": "Registered handler sleeps 10 ms then returns payload.",
            "cpu_bound": "Registered deterministic 200,000-iteration integer hash loop; result depends on loop output.",
        },
    }

    rows = []
    try:
        env["WORKER_CAPACITY"] = "1"
        # Keep only the coordinator alive across configuration groups. Restarting
        # it between groups clears volatile worker sessions left by stopped
        # containers, so stale sessions cannot inflate capacity or receive work.
        initial = run(compose + ["up", "--build", "--detach", "coordinator"])
        print(initial.stdout, end="", flush=True)

        for worker_count in map(int, args.workers.split(",")):
            for capacity in map(int, args.capacities.split(",")):
                env["WORKER_CAPACITY"] = str(capacity)
                count_a = (worker_count + 1) // 2
                count_b = worker_count // 2
                run(compose + ["stop", "worker-a", "worker-b"], check=False, timeout=120)
                restarted = run(compose + ["restart", "coordinator"], timeout=180)
                print(restarted.stdout, end="", flush=True)
                for _ in range(90):
                    healthy = run(compose + ["ps", "--format", "json", "coordinator"],
                                  check=False, timeout=15)
                    if healthy.returncode == 0 and '"Health":"healthy"' in healthy.stdout:
                        break
                    time.sleep(0.2)
                else:
                    raise RuntimeError("coordinator did not become healthy after configuration reset")
                start = run(compose + ["up", "--detach", "--no-deps", "--force-recreate",
                                       "--scale", f"worker-a={count_a}", "--scale", f"worker-b={count_b}",
                                       "worker-a", "worker-b"], timeout=180)
                print(start.stdout, end="", flush=True)
                for _ in range(90):
                    ready = run(compose + ["exec", "-T", "coordinator", "/app/execfabric_cli",
                                           "127.0.0.1:50051", "metrics"], check=False, timeout=15)
                    if ready.returncode == 0 and f"workers={worker_count}" in ready.stdout:
                        break
                    time.sleep(0.2)
                else:
                    raise RuntimeError(f"worker registration timeout for count={worker_count}, capacity={capacity}: {ready.stdout}")

                for workload in args.workloads.split(","):
                    for task_count in map(int, args.task_counts.split(",")):
                        for trial in range(1, args.trials + 1):
                            command = compose + ["exec", "-T", "coordinator", "/app/execfabric_grpc_benchmark",
                                                 "coordinator:50051", workload, str(task_count),
                                                 str(worker_count), str(capacity), str(trial)]
                            raw = run(command, timeout=600)
                            row = json.loads(raw.stdout.strip().splitlines()[-1])
                            rows.append(row)
                            print(json.dumps(row, sort_keys=True), flush=True)

        with (output / "raw.csv").open("w", newline="", encoding="utf-8") as handle:
            writer = csv.DictWriter(handle, fieldnames=list(rows[0].keys()))
            writer.writeheader()
            for row in rows:
                writer.writerow({key: json.dumps(value) if isinstance(value, list) else value
                                 for key, value in row.items()})

        grouped = {}
        for row in rows:
            key = (row["handler"], row["tasks"], row["capacity_per_worker"], row["workers"])
            grouped.setdefault(key, []).append(row)
        summaries = []
        for (handler, tasks, capacity, worker_count), values in sorted(grouped.items()):
            summaries.append({
                "handler": handler, "tasks": tasks, "capacity_per_worker": capacity,
                "workers": worker_count, "trials": len(values),
                "median_submission_tasks_per_second": statistics.median(x["submission_tasks_per_second"] for x in values),
                "median_completion_tasks_per_second": statistics.median(x["completion_tasks_per_second"] for x in values),
                "median_latency_p50_ms": statistics.median(x["latency_p50_ms"] for x in values),
                "median_latency_p95_ms": statistics.median(x["latency_p95_ms"] for x in values),
                "median_latency_p99_ms": statistics.median(x["latency_p99_ms"] for x in values),
            })
        for summary in summaries:
            baseline = next((x for x in summaries if x["handler"] == summary["handler"] and
                             x["tasks"] == summary["tasks"] and
                             x["capacity_per_worker"] == summary["capacity_per_worker"] and x["workers"] == 1), None)
            summary["relative_speedup"] = (summary["median_completion_tasks_per_second"] /
                                            baseline["median_completion_tasks_per_second"] if baseline else None)
        metadata["successful_trials"] = len(rows)
        metadata["summary"] = summaries
        (output / "metadata.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
        print(f"raw benchmark data: {output / 'raw.csv'}", flush=True)
        print(f"benchmark metadata and medians: {output / 'metadata.json'}", flush=True)
    finally:
        run(compose + ["down", "--volumes", "--remove-orphans"], check=False, timeout=120)


if __name__ == "__main__":
    main()
