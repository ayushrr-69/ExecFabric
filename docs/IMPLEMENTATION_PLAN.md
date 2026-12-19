# Implementation plan

Keep each milestone independently buildable. Complete its acceptance checks and handoff before asking for approval to start the next milestone.

| Milestone | Deliverable | Acceptance criteria | Focused hours |
| --- | --- | --- | --- |
| Foundation | README, contributor instructions, four planning documents, CMake defaults, and Git ignore rules. | All eight approved files exist in the existing repository. CMake configures and builds. The README documents the current build and approval gate. | 2–3 |
| 1. Local executor | Task model, handler registry, synchronized priority queue, fixed-size thread pool, and local demo. | Run registered tasks through the demo. Tests cover concurrency limits, priority and FIFO ties, concurrent producers, handler exceptions, and drain-and-join. | 9–12 |
| 2. Distributed execution | Coordinator, worker, CLI, Protocol Buffers, and unary gRPC over in-memory coordinator state. | Submit and inspect work through the CLI. Two worker processes register and execute tasks. Integration tests cover capacity, distinct concurrent claims, duplicate and stale completion reports, and ambiguous pull retries. | 10–14 |
| 3. Durable recovery | SQLite store, heartbeat renewal, bounded retries, and attempt validation. | Verify state after coordinator restart, stale and duplicate reports, expiry boundaries, and retry exhaustion. Kill a worker after confirming its assignment and observe another worker finish a new attempt. | 14–20 |
| 4. MVP verification | Scriptable fault demo, team-facing run instructions, and metrics. | Build and pass tests on Linux or WSL2 from a fresh checkout. Demo priority, worker recovery, and coordinator restart. Metrics report outcomes, retries, and expirations. | 7–10 |
| 5. Portfolio polish | Docker Compose, Linux GitHub Actions, and reproducible performance results. | Linux CI passes. Compose runs a multi-worker demo. A benchmark report includes actual repeated results and reproduction commands. The README explains limitations and demo steps. | 14–24 |

The MVP estimate is 42–59 focused hours. At roughly six hours per day, budget 7–10 days. A polished version is estimated at 56–83 focused hours total and 14–21 calendar days with review and debugging time. Build integration and process-level recovery tests are the largest schedule uncertainties.

## Planned repository layout

```text
ExecFabric/
  README.md
  AGENTS.md
  CMakeLists.txt
  .gitignore
  docs/
    REQUIREMENTS.md
    ARCHITECTURE.md
    IMPLEMENTATION_PLAN.md
    LEARNING_GUIDE.md
    PROGRESS.md
    decisions/
  include/execfabric/
  src/core/
  src/coordinator/
  src/worker/
  src/cli/
  proto/
  tests/
  benchmarks/
  scripts/
  .github/workflows/
```

Create directories and progress files as the relevant implementation work arrives.

## Verification plan

- Start GoogleTest and CTest in Milestone 1. Control dispatch in queue-order tests and use bounded synchronization instead of relying on thread timing.
- Inject a controllable clock for expiry and retries. Use temporary SQLite files to test reopen and transaction behavior. Exercise actual coordinator and worker processes in the recovery tests.
- Use Linux CI during polish. Run ThreadSanitizer on local concurrency tests when supported.
- Use Google Benchmark for local queue and executor measurements. Use a Python driver for end-to-end workloads and compare direct serial execution, a local pool, and distributed runs with one, two, and four workers. Compare both fixed total slots and increasing slot counts.
- Record completed tasks per second, p50/p95/p99 end-to-end latency, queue wait by priority, recovery time, retries, and CPU and memory where available. Document workload, commit, configuration, hardware, and repeated results. Treat single-host results as single-host measurements.

## Optional milestones after polish

| Extension | Acceptance criteria | Focused hours |
| --- | --- | --- |
| Backpressure and draining | Excess submissions receive an overload response. Draining stops new claims and lets active attempts finish or expire by the documented deadline. | 6–10 |
| Idempotency and retry operations | Repeated identical submissions return one task ID. Conflicting payloads are rejected. Backoff bounds are tested and operators can inspect and explicitly redrive dead-letter tasks. | 8–14 |
| DAG execution | Topological ordering detects cycles. Dependents become eligible after prerequisite success and follow a documented failure policy. | 10–18 |
| Scheduling experiments | Tests check resource eligibility and aging behavior. Reproducible mixed workloads compare priority and FIFO task selection and round-robin and least-loaded placement where applicable. | 10–18 |
