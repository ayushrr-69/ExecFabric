#!/usr/bin/env python3
"""Build a clean Compose deployment and run a small configuration matrix."""

import argparse
import os
import platform
import subprocess
import sys
import uuid
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def run(command, *, env=None, check=True, timeout=900):
    print("$ " + " ".join(command), flush=True)
    return subprocess.run(command, cwd=ROOT, env=env, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          check=check, timeout=timeout)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--task-counts", default="10,25")
    parser.add_argument("--workers", default="1,2")
    parser.add_argument("--capacities", default="1,2")
    parser.add_argument("--trials", type=int, default=2)
    args = parser.parse_args()
    project = "ef-bench-" + uuid.uuid4().hex[:8]
    compose = ["docker", "compose", "--progress", "plain", "-f", "compose.yaml", "-p", project]
    env = os.environ.copy()
    env["LEASE_DURATION_MS"] = "10000"
    print(f"environment: platform={platform.platform()} python={platform.python_version()} "
          f"machine={platform.machine()} cpus={os.cpu_count()} build=Release base=Ubuntu 22.04 "
          f"commit={os.environ.get('GITHUB_SHA', 'unknown')}", flush=True)
    try:
        host_cpu = subprocess.check_output(["lscpu"], text=True, stderr=subprocess.STDOUT)
        for line in host_cpu.splitlines():
            if line.startswith(("Model name:", "CPU(s):", "Thread(s) per core:", "Core(s) per socket:", "Socket(s):")):
                print("host " + line.strip(), flush=True)
    except (FileNotFoundError, subprocess.CalledProcessError):
        print("host CPU details unavailable", flush=True)
    try:
        toolchain_image = project + "-toolchain"
        build_toolchain = run(["docker", "build", "--progress=plain", "--target", "build",
                               "--tag", toolchain_image, "--file", "docker/coordinator.Dockerfile", "."], env=env)
        print(build_toolchain.stdout, end="", flush=True)
        toolchain = run(["docker", "run", "--rm", "--entrypoint", "/bin/sh", toolchain_image,
                         "-c", "g++ --version | head -n 1; cmake --version | head -n 1"], env=env)
        print("benchmark toolchain:\n" + toolchain.stdout, end="", flush=True)
        initial_env = env.copy()
        initial_env["WORKER_CAPACITY"] = "1"
        build = run(compose + ["up", "--build", "--detach"], env=initial_env)
        print(build.stdout, end="", flush=True)
        for worker_count in map(int, args.workers.split(",")):
            for capacity in map(int, args.capacities.split(",")):
                config_env = env.copy()
                config_env["WORKER_CAPACITY"] = str(capacity)
                services = ["coordinator", "worker-a"] + (["worker-b"] if worker_count == 2 else [])
                run(compose + ["stop", "worker-a", "worker-b"], env=config_env, check=False)
                run(compose + ["up", "--detach", "--force-recreate", *services], env=config_env)
                # Wait for the coordinator RPC health check and worker registration before a trial.
                for _ in range(90):
                    ready = run(compose + ["exec", "-T", "coordinator", "/app/execfabric_cli",
                                            "127.0.0.1:50051", "metrics"], env=config_env, check=False, timeout=10)
                    if ready.returncode == 0 and "workers=" in ready.stdout:
                        expected = worker_count
                        if f"workers={expected}" in ready.stdout:
                            break
                    import time
                    time.sleep(1)
                else:
                    raise RuntimeError(f"Workers did not become ready for count={worker_count}, capacity={capacity}: {ready.stdout}")
                for task_count in map(int, args.task_counts.split(",")):
                    command = [sys.executable, "benchmarks/benchmark_cli.py", "--project", project,
                               "--workers", str(worker_count), "--capacity", str(capacity),
                               "--tasks", str(task_count), "--trials", str(args.trials)]
                    result = run(command, env=config_env, timeout=900)
                    print(result.stdout, end="", flush=True)
    finally:
        run(compose + ["down", "--volumes", "--remove-orphans"], env=env, check=False, timeout=60)
        run(["docker", "image", "rm", project + "-toolchain"], env=env, check=False, timeout=60)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        print(f"benchmark failed: {error}", file=sys.stderr)
        sys.exit(1)
