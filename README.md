# ExecFabric

ExecFabric is a C++20 distributed task scheduler with a single gRPC coordinator, independent worker processes, and SQLite-backed task state. It schedules registered handlers by priority/FIFO order and retries eligible work after worker or coordinator failure.

## Verified results

| Evidence | Observed result |
| --- | --- |
| Regular hosted Ubuntu CTest | **30/30 passed** |
| Hosted ThreadSanitizer CTest | **30/30 passed**, no diagnostics |
| Worker crash experiments | **20/20 recovered** |
| Coordinator crash/restart experiments | **20/20 recovered** |
| Local benchmark matrix | **180/180 trials completed** |
| Controlled-delay comparison | **3.29x** measured throughput for four workers vs. one |

The CI results are from [GitHub Actions run 46](https://github.com/ayushrr-69/ExecFabric/actions/runs/50529287744), commit [`1029f678`](https://github.com/ayushrr-69/ExecFabric/commit/1029f678b1f688f10c4d61310921cfc9389e7893). That commit predates the repository-hygiene-only changes currently being prepared; see [verification records](docs/VERIFICATION.md) for scope and exact references. The fault experiments and benchmark are single-host Docker Desktop measurements, not multi-machine scaling or production reliability evidence.

The 3.29x result is specifically for 1,000 `benchmark_delay` tasks, 10 ms controlled handler delay, worker capacity one, and five trials: median completion throughput was 17.582 tasks/s with one worker and 57.918 tasks/s with four. End-to-end measurements include client, RPC, polling, and container overhead. See the [raw results and environment](benchmarks/results/20261219T182103Z-cfd9d21-local/) and [benchmark methodology](docs/BENCHMARKS.md).

![Measured throughput by worker configuration](assets/benchmark-throughput.svg)

## Architecture

![ExecFabric process and storage architecture](assets/architecture.svg)

The CLI submits and queries tasks. The coordinator owns priority/FIFO scheduling, atomic assignment, worker sessions, metrics, leases, retries, and durable state. Workers pull tasks and execute registered handlers through the independent local thread pool. SQLite transactions preserve committed task state across coordinator restarts.

## Features

- C++20 local executor with a thread-safe priority queue and fixed-size thread pool.
- Unary gRPC APIs for task submission/status, worker registration, task acquisition, heartbeat, completion, and metrics.
- SQLite-backed task state, coordinator-controlled leases, bounded attempts, and rejection of stale completions.
- Private Docker Compose deployment with one coordinator and two workers.
- Deterministic unit and multiprocess recovery tests, Ubuntu CI, and an empirical benchmark harness.

## Quick start

Build and run tests on a Linux C++20 toolchain with CMake, gRPC, Protobuf, SQLite, and GoogleTest:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/local_execution_demo
```

Run the local executor demo with the project target documented in CMake. For the distributed deployment, Docker Desktop or Docker Engine with Compose is required:

```sh
docker compose build
docker compose up --detach
docker compose ps
docker compose exec coordinator /app/execfabric_cli coordinator:50051 submit echo 0 hello
docker compose exec coordinator /app/execfabric_cli coordinator:50051 metrics
docker compose logs --follow coordinator worker-a worker-b
docker compose down
```

The Compose network is internal and does not publish the gRPC endpoint on the host. SQLite data remains in the named volume after `docker compose down`. Remove that volume only when intentionally deleting the database. See the [operations guide](docs/OPERATIONS.md) for task status, shutdown, persistence, and fault recovery commands.

## Fault recovery and testing

Run the isolated multi-process Docker smoke test with:

```sh
python3 tests/docker_compose_smoke.py
```

It verifies that both workers execute work, committed results survive coordinator restart, and killing a task-owning worker leads to lease expiry and reassignment on a later attempt. It uses an isolated Compose project and cleans up its own resources. For regular and ThreadSanitizer builds, see [verification commands and results](docs/VERIFICATION.md). Hosted Ubuntu is the verified TSan environment; the local WSL2 runtime has previously failed before test execution with an unsupported memory mapping.

## Limitations and security

ExecFabric has one coordinator and one local SQLite database. It provides at-least-once handler execution: a task can run again after an ambiguous completion or expired lease, and external side effects are not exactly once. There is no coordinator failover, replicated storage, multi-host validation, arbitrary client-supplied executable code, or production availability claim.

The gRPC service uses insecure credentials. Compose keeps it on a private internal network with no published port; this is suitable only for trusted local use. Do not expose it publicly without TLS, authentication, authorization, and network controls. Dependencies and base images are not fully pinned by digest/snapshot; review the [security and audit notes](docs/VERIFICATION.md). No license has been selected, so do not infer reuse permissions.

## Documentation

- [Requirements](docs/REQUIREMENTS.md) · [architecture](docs/ARCHITECTURE.md) · [learning guide](docs/LEARNING_GUIDE.md) · [verification](docs/VERIFICATION.md)
- [benchmarks](docs/BENCHMARKS.md) · [operations](docs/OPERATIONS.md) · [architecture decisions](docs/decisions/) · [demo recording](docs/DEMO_RECORDING.md) · [technical release notes](docs/RELEASE_NOTES.md)
