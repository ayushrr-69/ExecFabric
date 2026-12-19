#!/usr/bin/env python3
"""Measure end-to-end work through the shipped CLI against a running deployment.

Run from the host in the Compose network namespace via `docker compose exec`; no
test executable or private coordinator API is used. Status polling is included in
end-to-end latency and is therefore part of the documented measurement method.
"""

import argparse
import json
import math
import re
import statistics
import subprocess
import time
import uuid


def percentile(values, p):
    ordered = sorted(values)
    return ordered[max(0, math.ceil(p * len(ordered)) - 1)]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tasks", type=int, required=True)
    parser.add_argument("--trials", type=int, default=3)
    parser.add_argument("--workers", type=int, required=True, help="Configured live worker process count")
    parser.add_argument("--capacity", type=int, required=True, help="Configured capacity per worker")
    parser.add_argument("--project", required=True)
    parser.add_argument("--output", help="Optional JSON Lines output path")
    args = parser.parse_args()
    if min(args.tasks, args.trials, args.workers, args.capacity) < 1:
        parser.error("tasks, trials, workers, and capacity must all be positive")

    compose = ["docker", "compose", "-f", "compose.yaml", "-p", args.project]

    def cli(*parts):
        call = compose + ["exec", "-T", "coordinator", "/app/execfabric_cli", "127.0.0.1:50051", *parts]
        return subprocess.check_output(call, text=True, stderr=subprocess.STDOUT).strip()

    rows = []
    run_token = uuid.uuid4().hex[:8]
    for trial in range(1, args.trials + 1):
        task_ids = []
        submitted_at = {}
        batch_start = time.perf_counter()
        submit_start = batch_start
        for index in range(args.tasks):
            token = f"bench-{run_token}-{trial}-{index}"
            before = time.perf_counter()
            task_id = cli("submit", "echo", "0", token)
            submitted_at[task_id] = before
            task_ids.append(task_id)
        submit_seconds = time.perf_counter() - submit_start

        terminal_at = {}
        final_status = {}
        deadline = time.monotonic() + max(90, args.tasks * 3)
        while len(terminal_at) < len(task_ids) and time.monotonic() < deadline:
            for task_id in task_ids:
                if task_id in terminal_at:
                    continue
                output = cli("status", task_id)
                match = re.search(r"state=(\w+) worker=(\S*) attempt=(\d+)", output)
                if not match:
                    raise RuntimeError(f"Unrecognized CLI task status: {output}")
                if match.group(1) in ("SUCCEEDED", "FAILED"):
                    terminal_at[task_id] = time.perf_counter()
                    final_status[task_id] = (match.group(1), match.group(2), int(match.group(3)))
            if len(terminal_at) < len(task_ids):
                time.sleep(0.05)
        if len(terminal_at) != len(task_ids):
            raise RuntimeError(f"Timed out waiting for {len(task_ids) - len(terminal_at)} tasks")
        failed = {task: final_status[task] for task in task_ids if final_status[task][0] != "SUCCEEDED"}
        if failed:
            raise RuntimeError(f"Benchmark tasks failed: {failed}")
        workload_seconds = max(terminal_at.values()) - batch_start
        latencies_ms = [(terminal_at[task] - submitted_at[task]) * 1000 for task in task_ids]
        rows.append({
            "trial": trial,
            "tasks": args.tasks,
            "workers": args.workers,
            "capacity_per_worker": args.capacity,
            "handler": "echo (150 ms controlled handler)",
            "submission_seconds": round(submit_seconds, 6),
            "submission_tasks_per_second": round(args.tasks / submit_seconds, 3),
            "completion_seconds_from_first_submit": round(workload_seconds, 6),
            "completion_tasks_per_second": round(args.tasks / workload_seconds, 3),
            "latency_p50_ms": round(percentile(latencies_ms, 0.50), 3),
            "latency_p95_ms": round(percentile(latencies_ms, 0.95), 3),
            "workers_observed": sorted({final_status[task][1] for task in task_ids}),
        })
    summary = {
        "workers": args.workers,
        "capacity_per_worker": args.capacity,
        "tasks_per_trial": args.tasks,
        "trials": args.trials,
        "median_submission_tasks_per_second": round(statistics.median(row["submission_tasks_per_second"] for row in rows), 3),
        "median_completion_tasks_per_second": round(statistics.median(row["completion_tasks_per_second"] for row in rows), 3),
        "median_latency_p50_ms": round(statistics.median(row["latency_p50_ms"] for row in rows), 3),
        "median_latency_p95_ms": round(statistics.median(row["latency_p95_ms"] for row in rows), 3),
        "trials_detail": rows,
    }
    encoded = json.dumps(summary, sort_keys=True)
    print(encoded, flush=True)
    if args.output:
        with open(args.output, "a", encoding="utf-8") as output:
            output.write(encoded + "\n")


if __name__ == "__main__":
    main()
