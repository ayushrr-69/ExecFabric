# Verification record

This file records observed results and their source commits. A passing test suite is evidence for those test cases and environments; it is not a production reliability guarantee.

## Latest hosted verification

GitHub Actions [run 49](https://github.com/ayushrr-69/ExecFabric/actions/runs/50536401638) verified cleanup commit [`2a6fffb754d47409a89280d74743d0477e502b11`](https://github.com/ayushrr-69/ExecFabric/commit/2a6fffb754d47409a89280d74743d0477e502b11):

- Regular Ubuntu build and CTest: **30/30 passed**.
- ThreadSanitizer build and CTest: **30/30 passed**, no sanitizer diagnostics.
- Docker Compose crash/restart recovery smoke test: passed.
- Persistent gRPC benchmark smoke and CLI benchmark matrix: passed.

The preceding portfolio source verification is [run 46](https://github.com/ayushrr-69/ExecFabric/actions/runs/50529287744) for commit [`1029f678b1f688f10c4d61310921cfc9389e7893`](https://github.com/ayushrr-69/ExecFabric/commit/1029f678b1f688f10c4d61310921cfc9389e7893), with the same 30/30 regular and TSan results and Docker smoke/benchmark checks. Run 49 is the exact cleanup commit verification.

## Local cleanup verification

On the cleanup working tree derived from commit `4a064be7fe41d79995f498faf202fb89569b1102`, Docker Desktop used Linux containers (Docker 29.10.2, Compose 5.8.1):

- `docker compose build`: coordinator, worker A, and worker B images built successfully.
- The regular Ubuntu test image built and CTest passed **30/30** (23.68 seconds total, including 22.47 seconds for process integration).
- `python tests/docker_compose_smoke.py`: passed. Both workers executed tasks; committed results survived coordinator restart; killing the assigned worker led to lease expiry and successful attempt-2 completion by the other worker. Final metrics showed three successful tasks, one retry, and one lease expiration. The script used a unique Compose project and cleaned up its own volume.
- Local TSan was not rerun. The previously recorded WSL2 runtime mapping failure is why hosted Ubuntu remains the TSan verification environment.

GitHub Actions run 49 reports regular CTest **30/30** (23.14 seconds total) and hosted ThreadSanitizer CTest **30/30** (62.18 seconds total), with no TSan diagnostics. The multi-process Compose smoke and benchmark matrix both passed. This run tested commit `2a6fffb754d47409a89280d74743d0477e502b11` exactly; the subsequent verification-record-only commit does not change application code or test inputs.

## Reliability experiments

At portfolio-verification source commit [`cfd9d218e0c8f157d286ea5fb081f79db1f0ac34`](https://github.com/ayushrr-69/ExecFabric/commit/cfd9d218e0c8f157d286ea5fb081f79db1f0ac34), the extended local fault experiment completed **20/20** repetitions for worker-crash recovery and **20/20** coordinator-crash/restart recovery. Median time to observe successful recovery was 6.062 seconds after worker termination and 10.481 seconds after coordinator crash. Concurrent acquisition claims passed **100/100** repeats; duplicate-completion/stale-report checks passed **100/100** repeats. These measurements include configured lease and restart delays and are not availability targets.

The original run records and summary are preserved in [`docs/logs/reliability/`](logs/reliability/). The summary reports both crash paths for every repetition; individual logs retain the observed events and task outcomes.

## Benchmark evidence

The benchmark at [`benchmarks/results/20261219T182103Z-cfd9d21-local/`](../benchmarks/results/20261219T182103Z-cfd9d21-local/) completed **180/180** trials: five trials for each of 36 configurations across task counts, worker counts, capacities, and two registered workloads. Raw per-trial measurements, environment metadata, and chart-generation inputs are committed alongside the result charts.

Environment: Windows 11 with WSL2 and Docker Desktop 29.10.2; Compose 5.8.1; host Intel Core i7-13620H (16 logical CPUs), 15.63 GiB visible memory; Docker Linux VM configured with 16 CPUs and 7.57 GiB; Ubuntu 22.04 containers; GCC 11.4.0; CMake 3.22; Release build; gRPC 1.30.2, Protobuf 3.12.4, SQLite 3.37.2. These package and base-image versions were observed during the run; the build does not pin all packages or the base image by digest.

For 1,000 `benchmark_delay` tasks, capacity one, and five trials, median completion throughput was 17.582 tasks/s with one worker and 57.918 tasks/s with four workers (3.29x the one-worker measurement). Median p50/p95 end-to-end latency was 25,900.466/48,406.265 ms with one worker and 8,861.945/14,725.643 ms with four workers. The handler has a controlled 10 ms delay; these end-to-end results include client, RPC, polling, and local container overhead. At capacity four, throughput was approximately 60 tasks/s and did not rise with more workers. This is a single-host result, not multi-machine scaling evidence or a general performance claim.

Reproduce the matrix with:

```sh
python3 benchmarks/run_grpc_benchmarks.py
```

The exact run used the default 180-trial matrix; parameters and measured environment are recorded in `metadata.json`, and raw samples are in `raw.csv`. For the CLI based Compose benchmark, see `benchmarks/run_compose_benchmarks.py` and `docs/BENCHMARKS.md`.

## Reproduction commands

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DEXECFABRIC_ENABLE_TSAN=ON
cmake --build build-tsan --parallel
ctest --test-dir build-tsan --output-on-failure
docker compose build
python3 tests/docker_compose_smoke.py
```

Hosted Ubuntu is the verified ThreadSanitizer environment. The local WSL2/Docker Desktop runtime previously failed before test execution with `FATAL: ThreadSanitizer: unexpected memory mapping`; do not interpret that local runtime failure as a sanitizer pass.

## Repository hygiene and security review

Gitleaks v8.30.1 scanned all commits reachable from local branches/tags (`git --log-opts='--all --full-history'`) and the current working tree; both scans reported no credential findings. The review also checked tracked, ignored and untracked files, branches, tags, build outputs, local databases, logs, workflows, Docker configuration, and gRPC listener exposure. This is a scoped audit, not proof that the repository is completely secure.

The repository has no license selected. Git history contains historical personal author email addresses; values are intentionally omitted here. Removing them would require history rewriting, which was not authorized. The coordinator uses insecure gRPC credentials and is intended for a trusted private network; Compose publishes no host port and uses an internal network. Do not expose it to the public Internet.

The Docker build uses Ubuntu 22.04 with package-manager dependencies and mutable tags/package repositories rather than digest/snapshot pinning. Ubuntu's current Jammy gRPC security notice identifies fixes for affected package versions through Ubuntu Pro ESM; the project's ordinary Jammy package build does not establish that those fixes are present. Review [Ubuntu USN-9226-1](https://ubuntu.com/security/notices/USN-9226-1) and update/pin dependencies before deploying an exposed service. No exhaustive dependency CVE scan or SBOM has been produced.

## Architecture and project review references

Milestone review points: M1 `f87df84690a224668a132b406016d4cf7a4f03ed`; M2 `cb358bf200b84d61413a1f1809e7da62a95d1c4e`; M3 `9031c495e2255d99c0561f4102065f8eff6426c3`; M4 `97c094c95ffb8e6a7ea16dac2e252d690324ac91`; M5 `cb86ce9939ba1aec61b458fa43067a9a6725bb0c`. These are approval references, not a claim that each commit independently satisfies the current full test suite.

Known limits remain: one coordinator and one SQLite database, at-least-once handler execution, no exactly-once external side effects, no coordinator failover, no TLS or authentication, no multi-host validation, and no production availability claim.
