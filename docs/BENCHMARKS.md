# Benchmark methodology and results

## Recorded run

The results below come from the persistent gRPC benchmark runner on source commit `cfd9d218e0c8f157d286ea5fb081f79db1f0ac34` (2026-12-19 UTC). The host was Windows 11 Home Single Language 10.0.26300, with a 13th Gen Intel Core i7-13620H, 16 logical CPUs, and 15.63 GiB visible memory. Docker Desktop used its WSL2 backend: Linux `6.6.87.2-microsoft-standard-WSL2`, Docker Engine/client 29.10.2, Compose 5.8.1, 16 reported CPUs, and 7.57 GiB reported VM memory. WSL Python was 3.10.12. The containers used Ubuntu 22.04, GCC 11.4.0, CMake 3.22.1, gRPC 1.30.2, Protobuf 3.12.4 and SQLite 3.37.2 in Release configuration.

Raw trial observations, task-level latency samples, Docker and host metadata, and summaries are committed in [`raw.csv`](../benchmarks/results/20261219T182103Z-cfd9d21-local/raw.csv) and [`metadata.json`](../benchmarks/results/20261219T182103Z-cfd9d21-local/metadata.json). The run completed 180 successful trials: 100, 500 and 1,000 tasks; one, two and four workers; per-worker capacity one and four; and five trials for both handlers in every configuration.

## Workloads and method

- `benchmark_delay` sleeps for 10 ms and returns its input with the worker identity.
- `cpu_bound` runs a fixed, deterministic 200,000-iteration integer hash loop and returns the result.
- Each trial uses one persistent C++ gRPC channel and stub. It submits requests serially, then polls `GetTask` serially until all tasks reach `SUCCEEDED`. RPC deadlines are explicit; a trial has a five-minute bounded completion wait.
- Submission throughput is task count divided by serial submission duration. Completion throughput is task count divided by the time from the start of the first submit until the last success is observed. Per-task latency starts immediately before its submit RPC and ends when polling observes `SUCCEEDED`. p50, p95 and p99 use the nearest-rank observation after sorting each trial's latency samples. Published rows are medians across five trial-level measurements.
- Worker configurations run in an isolated Compose project and SQLite volume. The runner restarts the coordinator between configurations, clearing volatile stopped-worker sessions. The images and containers share the same local host; no remote network or other machines are involved.

These numbers include RPC serialization, coordinator and SQLite work, worker acquisition/completion, local container scheduling, and client polling. The status observation loop contributes to measured latency. They are system-path measurements, not executor-only microbenchmarks. Submission throughput is reported separately because task completion also includes execution and status observation.

## Full 1,000-task summary

Each cell is the median completion throughput (tasks/s) across five trials. Full p50/p95/p99 values for each setup and task count are in the raw data and metadata.

| Handler | Capacity per worker | 1 worker | 2 workers | 4 workers |
| --- | ---: | ---: | ---: | ---: |
| `benchmark_delay` | 1 | 17.582 | 33.911 | 57.918 |
| `benchmark_delay` | 4 | 60.903 | 60.185 | 60.056 |
| `cpu_bound` | 1 | 25.780 | 65.087 | 59.654 |
| `cpu_bound` | 4 | 63.083 | 59.004 | 58.247 |

Across the six `benchmark_delay` setups, five-trial median p50 values ranged from 5,853.323 to 25,900.466 ms and p95 from 9,807.376 to 48,406.265 ms. For `cpu_bound`, p50 ranged from 7,844.151 to 8,780.826 ms and p95 from 14,339.968 to 26,945.134 ms. The 1,000-task p99 values are also preserved in `metadata.json` for each configuration.

Median relative completion throughput against the one-worker baseline at the same capacity was:

| Handler | Capacity | 1 worker | 2 workers | 4 workers |
| --- | ---: | ---: | ---: | ---: |
| `benchmark_delay` | 1 | 1.00x | 1.93x | 3.29x |
| `benchmark_delay` | 4 | 1.00x | 0.99x | 0.99x |
| `cpu_bound` | 1 | 1.00x | 2.52x | 2.31x |
| `cpu_bound` | 4 | 1.00x | 0.94x | 0.92x |

The results do not show uniform scaling: capacity-four runs plateau around 60 tasks/s, and adding workers beyond two did not increase throughput in the CPU-bound capacity-one run. This local evidence exposes bottlenecks in the measured configuration; it does not prove a universal performance limit, linear scaling, or multi-machine horizontal scalability.

## Reproduction

From a clean checkout with Docker Desktop's Linux engine available:

```sh
python3 benchmarks/run_grpc_benchmarks.py
python3 benchmarks/make_charts.py \
  --input benchmarks/results/<run-directory>/raw.csv \
  --output-dir assets --tasks 1000
```

The default matrix is the 180-trial configuration described above. Benchmarking is separate from correctness tests and uses a unique Compose project and volume. The runner cleans up only its own project. Measurements vary with host scheduling, Docker VM resources, background load and polling; repeat runs rather than treating these values as guarantees.
