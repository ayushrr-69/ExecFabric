#!/usr/bin/env python3
"""Run extended repeatable reliability experiments outside routine CTest."""

import argparse
import json
import os
import re
import statistics
import subprocess
import time
import uuid
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--coordinator", required=True)
    parser.add_argument("--worker", required=True)
    parser.add_argument("--cli", required=True)
    parser.add_argument("--test-binary", required=True)
    parser.add_argument("--commit")
    parser.add_argument("--repetitions", type=int, default=20)
    parser.add_argument("--repeat-count", type=int, default=100)
    parser.add_argument("--skip-compose-stress", action="store_true",
                        help="Run the 1,000-task stress separately with run_grpc_benchmarks.py")
    parser.add_argument("--output-dir")
    args = parser.parse_args()
    if args.repetitions < 1 or args.repeat_count < 1:
        parser.error("repetition counts must be positive")

    sha = args.commit or subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    output = Path(args.output_dir) if args.output_dir else ROOT / "tests" / "results" / f"{stamp}-{sha[:7]}-reliability"
    if not output.is_absolute():
        output = ROOT / output
    output.mkdir(parents=True, exist_ok=False)

    crash_runs = []
    for repetition in range(1, args.repetitions + 1):
        started = time.monotonic()
        result = subprocess.run(["python3", str(ROOT / "tests" / "distributed_integration.py"),
                                 args.coordinator, args.worker, args.cli], cwd=ROOT,
                                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        (output / f"crash-run-{repetition:02d}.log").write_text(result.stdout, encoding="utf-8")
        worker = re.search(r"worker_crash_to_success_seconds=([0-9.]+)", result.stdout)
        coordinator = re.search(r"coordinator_crash_to_success_seconds=([0-9.]+)", result.stdout)
        record = {
            "repetition": repetition,
            "passed": result.returncode == 0 and worker is not None and coordinator is not None,
            "total_seconds": time.monotonic() - started,
            "worker_crash_to_success_seconds": float(worker.group(1)) if worker else None,
            "coordinator_crash_to_success_seconds": float(coordinator.group(1)) if coordinator else None,
        }
        crash_runs.append(record)
        print(json.dumps(record, sort_keys=True), flush=True)

    repeat_results = []
    filters = {
        "concurrent_claims": "CoordinatorServiceTest.ConcurrentClaimsAreUniqueAndRespectWorkerCapacity",
        "duplicate_completion": "CoordinatorServiceTest.CompletionIsIdempotentAndStaleReportIsRejected",
    }
    for label, test_filter in filters.items():
        result = subprocess.run([args.test_binary, f"--gtest_filter={test_filter}",
                                 f"--gtest_repeat={args.repeat_count}"], cwd=ROOT,
                                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900)
        (output / f"{label}-repeat.log").write_text(result.stdout, encoding="utf-8")
        passed_iterations = len(re.findall(r"\[\s+PASSED\s+\] 1 test\.", result.stdout))
        record = {"scenario": label, "requested_repetitions": args.repeat_count,
                  "passed_repetitions": passed_iterations, "return_code": result.returncode}
        repeat_results.append(record)
        print(json.dumps(record, sort_keys=True), flush=True)

    stress_result = None
    if args.skip_compose_stress:
        stress_result = {"skipped": True, "instruction": "Run the 1,000-task persistent gRPC benchmark separately."}
    else:
        stress_project = "ef-reliability-" + uuid.uuid4().hex[:8]
        stress_env = os.environ.copy()
        stress_env["WORKER_CAPACITY"] = "4"
        stress_env["LEASE_DURATION_MS"] = "30000"
        compose = ["docker", "compose", "-f", "compose.yaml", "-p", stress_project]

        def compose_run(arguments, *, check=True, timeout=900):
            result = subprocess.run(compose + arguments, cwd=ROOT, env=stress_env, text=True,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    check=False, timeout=timeout)
            if check and result.returncode:
                raise RuntimeError(f"Compose failed: {result.stdout}")
            return result

        try:
            compose_run(["up", "--build", "--detach", "--scale", "worker-a=2", "--scale", "worker-b=2"])
            for _ in range(90):
                ready = compose_run(["exec", "-T", "coordinator", "/app/execfabric_cli",
                                     "127.0.0.1:50051", "metrics"], check=False, timeout=15)
                if ready.returncode == 0 and "workers=4" in ready.stdout:
                    break
                time.sleep(0.2)
            else:
                raise RuntimeError("four-worker reliability stress deployment did not become ready")
            result = compose_run(["exec", "-T", "coordinator", "/app/execfabric_grpc_benchmark",
                                  "coordinator:50051", "cpu_bound", "1000", "4", "4", "1"], timeout=600)
            stress_result = json.loads(result.stdout.strip().splitlines()[-1])
            (output / "stress-1000-cpu-bound.json").write_text(json.dumps(stress_result, indent=2) + "\n", encoding="utf-8")
            print(json.dumps({"stress_tasks": stress_result["tasks"], "successful": True,
                              "completion_tasks_per_second": stress_result["completion_tasks_per_second"]}, sort_keys=True), flush=True)
        finally:
            compose_run(["down", "--volumes", "--remove-orphans"], check=False, timeout=120)

    summary = {
        "commit": sha,
        "measured_at_utc": datetime.now(timezone.utc).isoformat(),
        "worker_and_coordinator_crash_scenarios": {
            "requested_repetitions_each": args.repetitions,
            "passed_repetitions": sum(row["passed"] for row in crash_runs),
            "failed_repetitions": sum(not row["passed"] for row in crash_runs),
            "worker_recovery_seconds": [row["worker_crash_to_success_seconds"] for row in crash_runs],
            "coordinator_recovery_seconds": [row["coordinator_crash_to_success_seconds"] for row in crash_runs],
            "median_worker_recovery_seconds": statistics.median(row["worker_crash_to_success_seconds"] for row in crash_runs if row["worker_crash_to_success_seconds"] is not None),
            "median_coordinator_recovery_seconds": statistics.median(row["coordinator_crash_to_success_seconds"] for row in crash_runs if row["coordinator_crash_to_success_seconds"] is not None),
        },
        "repeated_unit_scenarios": repeat_results,
        "stress_workload": stress_result,
        "limitations": "Recovery timing measures process failure to successful task observation on one host; it is not a production availability SLO. Crash repetitions reuse one isolated database per invocation and exercise the existing distributed integration scenario.",
    }
    (output / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"reliability evidence: {output / 'summary.json'}", flush=True)
    if summary["worker_and_coordinator_crash_scenarios"]["failed_repetitions"] or not stress_result or (
            not args.skip_compose_stress and stress_result.get("tasks") != 1000) or any(
            row["return_code"] or row["passed_repetitions"] != row["requested_repetitions"]
            for row in repeat_results):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
