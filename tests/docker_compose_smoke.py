#!/usr/bin/env python3
"""Exercise the documented Compose deployment and its durable recovery paths."""

import os
import re
import subprocess
import sys
import time
import uuid
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
PROJECT = "ef-smoke-" + uuid.uuid4().hex[:8]
COMPOSE = ["docker", "compose", "-f", str(ROOT / "compose.yaml"), "-p", PROJECT]
TIMEOUT = 90


COMPOSE_ENV = os.environ.copy()
COMPOSE_ENV["WORKER_CAPACITY"] = "1"
COMPOSE_ENV["LEASE_DURATION_MS"] = "5000"


def run(args, *, check=True, timeout=120):
    return subprocess.run(args, cwd=ROOT, text=True, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, check=check, timeout=timeout,
                          env=COMPOSE_ENV)


def compose(*args, check=True, timeout=120):
    return run(COMPOSE + list(args), check=check, timeout=timeout)


def cli(*args):
    result = compose("exec", "-T", "coordinator", "/app/execfabric_cli",
                     "127.0.0.1:50051", *args, check=False)
    if result.returncode:
        raise RuntimeError(result.stdout.strip())
    return result.stdout.strip()


def submit(handler, payload):
    return cli("submit", handler, "0", payload).strip()


def status(task_id):
    output = cli("status", task_id)
    match = re.search(r"task=(\d+) state=(\w+) worker=(\S*) attempt=(\d+) result=(\S*) error=(.*)", output)
    if not match:
        raise RuntimeError(f"Could not parse status output: {output}")
    return {"id": int(match.group(1)), "state": match.group(2), "worker": match.group(3),
            "attempt": int(match.group(4)), "result": match.group(5), "error": match.group(6)}


def wait_for(predicate, description, timeout=TIMEOUT):
    deadline = time.monotonic() + timeout
    last = None
    while time.monotonic() < deadline:
        try:
            last = predicate()
            if last:
                return last
        except (RuntimeError, subprocess.SubprocessError):
            pass
        time.sleep(0.2)
    raise RuntimeError(f"Timed out waiting for {description}; last={last}")


def main():
    compose("up", "--build", "--detach", timeout=900)
    wait_for(lambda: "tasks=" in cli("metrics"), "coordinator readiness")
    worker_ids = compose("ps", "--status", "running", "-q", "worker-a", "worker-b").stdout.split()
    if len(worker_ids) != 2:
        raise RuntimeError(f"Expected two running worker containers, got {worker_ids}")

    # Hold two slots long enough for both independently registered workers to claim work.
    first = submit("outage_echo", "smoke-a")
    second = submit("outage_echo", "smoke-b")
    tasks = [first, second]
    completed = wait_for(lambda: [status(task) for task in tasks]
                         if all(status(task)["state"] == "SUCCEEDED" for task in tasks) else None,
                         "two worker results", timeout=45)
    owners = {task["worker"] for task in completed}
    if owners != {"worker-a", "worker-b"}:
        raise RuntimeError(f"Both workers did not execute tasks: {completed}")
    expected_payloads = {first: "smoke-a", second: "smoke-b"}
    if any(task["result"] != f"{task['worker']}:{expected_payloads[str(task['id'])]}" for task in completed):
        raise RuntimeError(f"Task result does not match its owner and input: {completed}")
    print(f"two-worker execution passed: {completed}", flush=True)

    # A coordinator restart must preserve committed rows in the named SQLite volume.
    compose("restart", "coordinator", timeout=60)
    wait_for(lambda: "tasks=" in cli("metrics"), "coordinator after restart")
    recovered = [status(task) for task in tasks]
    if any(task["state"] != "SUCCEEDED" for task in recovered):
        raise RuntimeError(f"Committed outcomes did not survive restart: {recovered}")
    print("coordinator restart preserved terminal results", flush=True)

    # Kill a worker only after its accepted-task log confirms it owns the test assignment.
    recovery_task = submit("slow_echo", "crash-recovery")
    accepted_log = wait_for(
        lambda: (lambda logs: logs if f"task_id={recovery_task}" in logs and "event=task_accepted" in logs else None)(
            compose("logs", "--no-color", "worker-a", "worker-b", check=False).stdout),
        "worker acceptance log")
    assigned = status(recovery_task)
    if assigned["worker"] not in {"worker-a", "worker-b"}:
        raise RuntimeError(f"Recovery task has no worker owner: {assigned}")
    compose("kill", "-s", "SIGKILL", assigned["worker"], timeout=20)
    recovered_task = wait_for(
        lambda: (lambda task: task if task["state"] == "SUCCEEDED" and task["attempt"] >= 2 else None)(status(recovery_task)),
        "lease recovery and reassignment", timeout=45)
    if recovered_task["worker"] == assigned["worker"]:
        raise RuntimeError(f"Task was not reassigned to the surviving worker: {recovered_task}")
    print(f"worker crash recovery passed: {recovered_task}", flush=True)
    print("final coordinator metrics: " + cli("metrics"), flush=True)
    logs = compose("logs", "--no-color", check=False).stdout
    print("verified structured lifecycle logs begin", flush=True)
    print(logs, end="" if logs.endswith("\n") else "\n", flush=True)
    print("verified structured lifecycle logs end", flush=True)
    return 0


if __name__ == "__main__":
    try:
        result = main()
    except Exception as exc:  # Surface compose logs on failure for CI diagnostics.
        print(f"Docker Compose smoke failed: {exc}", file=sys.stderr)
        try:
            print(compose("logs", "--no-color", check=False).stdout, file=sys.stderr)
        except Exception:
            pass
        result = 1
    finally:
        compose("down", "--volumes", "--remove-orphans", check=False, timeout=60)
    sys.exit(result)
