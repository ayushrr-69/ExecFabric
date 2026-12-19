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

- Thread-safe local priority queue and fixed-size C++20 executor.
- Unary gRPC submission, worker registration, pull acquisition, heartbeats, and completion reporting.
- SQLite transactions, leases, bounded attempts, idempotent receipts, and stale-attempt rejection.
- Structured lifecycle logs, task metrics, private Docker Compose deployment, and regular/TSan CI.

## Measurements

The CLI baseline includes CLI startup for each request. The persistent [gRPC benchmark client](benchmarks/grpc_benchmark.cpp) reuses a channel within each trial and measures controlled-delay and CPU-bound handlers. Raw observations and environment metadata are committed under `benchmarks/results/`; the plotting script regenerates these [throughput](assets/benchmark-throughput.svg), [latency](assets/benchmark-latency.svg), and [relative speedup](assets/benchmark-speedup.svg) charts.

Published tables include all tested worker counts, capacities, task counts, workloads, and repeated trials. Single-host measurements do not demonstrate multi-machine scaling. Review [benchmark methodology and results](docs/PROGRESS.md) before interpreting the charts.

## Docker quick start

```sh
docker compose build
docker compose up --detach
docker compose ps
docker compose exec coordinator /app/execfabric_cli coordinator:50051 submit echo 0 hello
docker compose exec coordinator /app/execfabric_cli coordinator:50051 metrics
docker compose down
```

The gRPC endpoint stays on a private internal network. SQLite data remains in the named volume `execfabric_coordinator-data` after `docker compose down`; remove that volume only when you intend to delete the local database. See [operations](docs/OPERATIONS.md) for shutdown, cleanup, health checks, and recovery demonstrations.

## Documentation

- [Requirements](docs/REQUIREMENTS.md) · [architecture and guarantees](docs/ARCHITECTURE.md)
- [Implementation roadmap](docs/IMPLEMENTATION_PLAN.md) · [learning guide](docs/LEARNING_GUIDE.md)
- [Development and verification history](docs/PROGRESS.md) · [decisions](docs/decisions/)
- [Operations](docs/OPERATIONS.md) · [demo recording](docs/DEMO_RECORDING.md) · [release notes and suggested metadata](docs/RELEASE_NOTES.md)

## Limitations

ExecFabric has one coordinator and one local SQLite database. Execution is at least once; a handler may run again after an ambiguous report or expired lease. Stale attempts cannot overwrite coordinator state, but external side effects are not exactly once. There is no coordinator failover, replicated storage, TLS/authenticated transport, multi-host validation, arbitrary executable payloads, DAG scheduler, or production availability claim. The default Compose network is private but uses insecure gRPC credentials and is for trusted local use only.
