# ExecFabric

ExecFabric is a C++20 distributed task scheduler with a single gRPC coordinator, independent worker processes, and SQLite-backed task state. It schedules registered handlers by priority/FIFO order and recovers eligible unfinished attempts after worker or coordinator failure.

## CI and verified results

[![C++ CI](https://github.com/ayushrr-69/ExecFabric/actions/workflows/ci.yml/badge.svg?branch=master)](https://github.com/ayushrr-69/ExecFabric/actions/workflows/ci.yml)

Regular CTest, ThreadSanitizer, and Docker Compose checks run in Ubuntu CI. See [the progress log](docs/PROGRESS.md) for exact commit SHAs, pass counts, fault outcomes, and measured benchmark data. Results describe tested runs, not production reliability or performance guarantees.

## Real execution and recovery

The [Compose smoke test](tests/docker_compose_smoke.py) uses real processes to verify work on both workers, completed-result persistence after coordinator restart, and attempt-2 recovery after a worker is killed. Its captured [fault-demo output](assets/demos/compose-fault-demo.log) is run evidence; the [recording guide](docs/DEMO_RECORDING.md) explains how to reproduce it or capture a fresh terminal session.

## Architecture

![ExecFabric process and storage architecture](assets/architecture.svg)

## Core capabilities

Thread-safe priority scheduling and fixed-size C++20 execution; unary gRPC submission, worker registration, pull acquisition, heartbeats and completion; SQLite transactions, leases and bounded retries; lifecycle logs, task metrics, private Compose deployment and regular/TSan CI.

## Measurements

The persistent [gRPC benchmark client](benchmarks/grpc_benchmark.cpp) reuses one channel per trial and measures controlled-delay and CPU-bound handlers. The [throughput](assets/benchmark-throughput.svg), [latency](assets/benchmark-latency.svg), and [speedup](assets/benchmark-speedup.svg) charts are generated from committed raw data.

Local Windows 11/WSL2 Docker Desktop results for 1,000 tasks are medians of five trials per configuration. Throughput is tasks/s; status polling and local container overhead contribute to end-to-end latency.

| Handler | Capacity each | 1 worker | 2 workers | 4 workers |
| --- | ---: | ---: | ---: | ---: |
| `benchmark_delay` | 1 | 17.58 | 33.91 | 57.92 |
| `benchmark_delay` | 4 | 60.90 | 60.19 | 60.06 |
| `cpu_bound` | 1 | 25.78 | 65.09 | 59.65 |
| `cpu_bound` | 4 | 63.08 | 59.00 | 58.25 |

Across the full matrix, delay-handler p50/p95 ranged 5.85–25.90/9.81–48.41 s; CPU-handler p50/p95 ranged 7.84–8.78/14.34–26.95 s. These local runs show a capacity-one delay improvement with more workers, while capacity-four runs plateau near 60 tasks/s; they do not establish multi-machine scaling. Full methods, environment, p99, all configurations and raw samples are in [benchmark results](docs/BENCHMARKS.md).

## Docker quick start

```sh
docker compose build && docker compose up -d
docker compose ps
docker compose exec coordinator /app/execfabric_cli coordinator:50051 submit echo 0 hello
docker compose exec coordinator /app/execfabric_cli coordinator:50051 metrics
docker compose down
```

The gRPC endpoint stays on a private internal network. SQLite data remains in the named volume `execfabric_coordinator-data` after `docker compose down`; remove that volume only when you intend to delete the local database. See [operations](docs/OPERATIONS.md) for shutdown, cleanup, health checks, and recovery demonstrations.

## Documentation

- [Requirements](docs/REQUIREMENTS.md) · [architecture](docs/ARCHITECTURE.md) · [roadmap](docs/IMPLEMENTATION_PLAN.md) · [learning guide](docs/LEARNING_GUIDE.md) · [progress and verification](docs/PROGRESS.md) · [benchmarks](docs/BENCHMARKS.md) · [operations](docs/OPERATIONS.md) · [decisions](docs/decisions/) · [demo recording](docs/DEMO_RECORDING.md) · [release notes](docs/RELEASE_NOTES.md)

## Limitations

ExecFabric has one coordinator and one local SQLite database. Execution is at least once; a handler may run again after an ambiguous report or expired lease. Stale attempts cannot overwrite coordinator state, but external side effects are not exactly once. There is no coordinator failover, replicated storage, TLS/authenticated transport, multi-host validation, arbitrary executable payloads, DAG scheduler, or production availability claim. The default Compose network is private but uses insecure gRPC credentials and is for trusted local use only.
