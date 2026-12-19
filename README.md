# ExecFabric

ExecFabric is a C++20 distributed batch task scheduler. A client submits a registered handler task to one coordinator; independent workers pull assignments, execute them in fixed-size thread pools, and report outcomes. SQLite stores durable task state. Coordinator-controlled leases and bounded attempts allow eligible tasks to be retried after worker or coordinator process failures.

## Architecture

```mermaid
flowchart LR
    CLI[Client CLI] -->|gRPC submit / status / metrics| C[Coordinator]
    C -->|short SQLite transactions| DB[(SQLite volume)]
    W1[Worker A\nLocalExecutor] -->|register / heartbeat / pull / report| C
    W2[Worker B\nLocalExecutor] -->|register / heartbeat / pull / report| C
    C -->|priority then FIFO assignments| W1
    C -->|priority then FIFO assignments| W2
```

The coordinator serializes state changes and uses SQLite transactions for atomic claims and completion receipts. Workers acquire only into free local slots. The local executor, queue, and handler registry remain independent of gRPC and SQLite. See [architecture and failure model](docs/ARCHITECTURE.md) for lifecycle details and guarantees.

## Core features

- C++20 task model, synchronized priority queue, fixed-size thread pool, and registered handlers.
- Separate coordinator, worker, and CLI processes communicating over Protocol Buffers and gRPC.
- Priority scheduling with FIFO ordering for equal priorities.
- SQLite-backed task state, attempt limits, leases, restart reconciliation, and idempotent completion receipts.
- Worker registration, session liveness, capacity tracking, task heartbeats, and lease-expiry recovery.
- Structured lifecycle logs and a `GetMetrics` RPC exposed by the CLI.
- GoogleTest/CTest unit and multi-process integration suites, plus application-code ThreadSanitizer CI.
- Private Docker Compose deployment with a named persistent SQLite volume and a repeatable fault smoke test.
- CLI-driven benchmark matrix for worker count, capacity, and workload size.

## Technology

C++20, CMake, gRPC, Protocol Buffers, SQLite, GoogleTest, Python 3, Docker, Docker Compose, GitHub Actions, and ThreadSanitizer.

## Build and test on Linux

Install CMake 3.20+, a C++20 compiler, Ninja, SQLite, Protobuf and gRPC development packages, and Python 3. On Ubuntu 22.04:

```sh
sudo apt-get update
sudo apt-get install --yes cmake g++ ninja-build protobuf-compiler protobuf-compiler-grpc \
  libprotobuf-dev libgrpc++-dev libsqlite3-dev python3
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

GoogleTest is fetched by CMake if it is not installed as a package. CTest applies bounded timeouts. To build and run the same suite with ThreadSanitizer on supported Linux GCC/Clang:

```sh
cmake -S . -B build-tsan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DEXECFABRIC_ENABLE_TSAN=ON
cmake --build build-tsan --parallel 2
ctest --test-dir build-tsan --output-on-failure
```

CI runs regular, ThreadSanitizer, Docker Compose smoke, and benchmark jobs on Ubuntu. See [current verified results](docs/PROGRESS.md); results are tied to specific commits and workflow runs.

## Local process demo

Start these in separate terminals from the repository root:

```sh
./build/execfabric_coordinator_server 127.0.0.1:50051 execfabric.db 10000
./build/execfabric_worker 127.0.0.1:50051 worker-a 1
./build/execfabric_worker 127.0.0.1:50051 worker-b 1
```

Use the CLI in another terminal:

```sh
./build/execfabric_cli 127.0.0.1:50051 submit echo 5 hello
./build/execfabric_cli 127.0.0.1:50051 status 1
./build/execfabric_cli 127.0.0.1:50051 metrics
```

`submit` accepts an optional attempt limit (default 3, range 1–100). The demo workers register `echo`, `slow_echo`, `outage_echo`, and `uppercase` handlers. The process example binds to loopback. The default gRPC transport is insecure and is intended for a trusted development environment only.

## Docker Compose deployment

Requirements: Docker Engine and the Docker Compose v2 plugin. The default Compose file starts one coordinator and two separately configured workers on an internal-only network; it publishes no ports. The coordinator database lives in the named `coordinator-data` volume.

```sh
docker compose up --build --detach
docker compose ps
docker compose logs --follow coordinator worker-a worker-b
```

Configure capacity and lease duration before startup, for example in the shell:

```sh
WORKER_CAPACITY=2 LEASE_DURATION_MS=10000 docker compose up --build --detach
```

Submit and inspect a task from inside the private network:

```sh
docker compose exec coordinator /app/execfabric_cli 127.0.0.1:50051 submit echo 5 hello
docker compose exec coordinator /app/execfabric_cli 127.0.0.1:50051 status 1
docker compose exec coordinator /app/execfabric_cli 127.0.0.1:50051 metrics
```

`docker compose restart coordinator` restarts the process while retaining the database volume. `docker compose down` stops and removes containers but keeps task data. `docker compose down --volumes` also deletes the database volume and its contents. Workers handle SIGTERM by stopping acquisition, draining accepted local tasks, and attempting pending reports within a bounded per-report policy; Compose allows up to 60 seconds before forcing container termination. A coordinator health check performs the metrics RPC. Worker health checks verify the process remains alive; they do not promise task progress.

Run the bounded deployment smoke scenario from a clean, isolated Compose project:

```sh
python3 tests/docker_compose_smoke.py
```

It builds and starts two workers, checks that each completed a task, restarts the coordinator and checks persisted outcomes, then kills a worker after confirming accepted task ownership and checks lease-based reassignment. The script uses a unique project and deletes only that project's volume on exit. Logs are emitted on failure.

Operational symptoms and recovery steps are in [the troubleshooting guide](docs/OPERATIONS.md).

## Fault recovery demonstration

With a local Linux build, run the same core process failure scenario used by CTest:

```sh
python3 tests/distributed_integration.py \
  ./build/execfabric_coordinator_server ./build/execfabric_worker ./build/execfabric_cli
```

It covers priority/FIFO dispatch, two workers, worker termination, lease reassignment, coordinator restart, attempt exhaustion, terminal-result persistence, and metrics. It uses bounded polling on RPC state and flushed structured log events rather than treating a fixed sleep as proof of progress.

## Benchmarking

The benchmark harness uses the shipped CLI/gRPC interface and a controlled `echo` handler (150 ms per invocation). It reports submission and completion throughput, per-task end-to-end latency p50/p95, configured worker count/capacity, and task count. Status polling is part of the latency measurement. It is a separate performance experiment, not a correctness test.

Run its default matrix with Docker Compose:

```sh
python3 benchmarks/run_compose_benchmarks.py
```

The default matrix compares one and two worker processes, capacity one and two per worker, ten and twenty-five tasks per trial, and two trials per configuration. CI prints each observed trial and the median summary. The exact environment, compiler/build configuration, methodology, and actual measurements for the reviewed commit are recorded in [the progress log](docs/PROGRESS.md). Values are not portable guarantees. A single-host Compose test measures local process and container behavior; it does not establish multi-machine horizontal scaling.

Verified baseline from [GitHub Actions run 41](https://github.com/ayushrr-69/ExecFabric/actions/runs/50502474150), benchmark source commit `b6da88bbe26384664fb126808d23573b43241ee6` (two trials per row):

| Workers | Capacity each | Tasks | Submit tasks/s | Complete tasks/s | p50 ms | p95 ms |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 1 | 10 | 9.354 | 4.665 | 1181.411 | 1193.163 |
| 1 | 1 | 25 | 9.146 | 4.637 | 2787.439 | 2832.150 |
| 1 | 2 | 10 | 9.340 | 4.677 | 1178.155 | 1189.235 |
| 1 | 2 | 25 | 9.101 | 4.624 | 2809.342 | 2852.319 |
| 2 | 1 | 10 | 9.321 | 4.674 | 1179.050 | 1193.339 |
| 2 | 1 | 25 | 9.023 | 4.592 | 2814.461 | 2886.563 |
| 2 | 2 | 10 | 9.278 | 4.668 | 1183.073 | 1200.467 |
| 2 | 2 | 25 | 9.093 | 4.620 | 2778.498 | 2854.793 |

This run used a GitHub-hosted Ubuntu 22.04.5 x86_64 runner with two vCPUs (Intel Xeon Platinum 8573C); the Release build used Ubuntu 22.04, GCC 11.4.0, and CMake 3.22.1. The handler was `echo` with a controlled 150 ms delay. The harness launches a CLI process for each submit and status query, and includes that overhead in its measurements. The results show little separation among worker configurations, so they do not support a worker-scaling performance claim. They are single-host container measurements, not multi-machine results.

## Correctness guarantees and limitations

With one coordinator and the same intact SQLite file, committed submissions and terminal results survive coordinator restart. Claims are transactional; worker capacity is bounded; attempts are finite; expired eligible tasks can be reassigned; accepted completion reports are idempotent; and stale attempts cannot overwrite a newer outcome. Acquisition replay remains stable until acknowledged.

Task execution is at least once. A handler can run more than once after an ambiguous report or expired lease, and attempt checks cannot undo external side effects. Handlers should be repeat-safe. ExecFabric has one coordinator and one local SQLite database; it has no coordinator failover, replicated storage, recovery from database-file loss, authenticated transport, or exactly-once side-effect guarantee. Local Compose tests use separate processes on one host and do not prove multi-machine scalability or production-grade reliability.

## Security and deployment boundaries

The Compose network is private and has no published gRPC port by default. gRPC credentials remain insecure inside that network. Do not attach untrusted containers or expose the service publicly. External deployment would require TLS, authenticated worker identities, authorization, request/rate limits, database backup and access controls, and an explicit network threat model. Clients submit registered handler names and payloads, not executable code.

## Portfolio summary

Designed and implemented ExecFabric, a C++20 distributed task scheduler with a priority/FIFO queue, fixed-size worker pools, gRPC coordinator/worker processes, SQLite-backed task state, bounded retries, leases, and stale-attempt protection. Added deterministic unit and multi-process crash/restart tests, ThreadSanitizer CI, private Docker Compose deployment, structured operational logs and metrics, and a CLI-driven benchmark harness. Verified behavior and measured performance are reported per commit in the project progress log; the system provides at-least-once execution under a single coordinator and does not claim exactly-once side effects or multi-machine scale.
