# Implementation plan

Keep each milestone independently buildable. Complete its acceptance checks and handoff before asking for approval to start the next milestone.

| Milestone | Deliverable | Acceptance criteria | Focused hours |
| --- | --- | --- | --- |
| Foundation | README, contributor instructions, four planning documents, CMake defaults, and Git ignore rules. | All eight approved files exist in the existing repository. CMake configures and builds. The README documents the current build and approval gate. | 2–3 |
| 1. Local executor | Task model, handler registry, synchronized priority queue, fixed-size thread pool, and local demo. | Run registered tasks through the demo. Tests cover concurrency limits, priority and FIFO ties, concurrent producers, handler exceptions, and drain-and-join. | 9–12 |
| 2. Distributed execution | Coordinator, worker, CLI, Protocol Buffers, and unary gRPC over in-memory coordinator state. | Submit and inspect work through the CLI. Two worker processes register and execute tasks. Integration tests cover capacity, distinct concurrent claims, duplicate and stale completion reports, and ambiguous pull retries. | 10–14 |
| 3. Durable recovery | SQLite store, heartbeat renewal, bounded retries, and attempt validation. | Verify state after coordinator restart, stale and duplicate reports, expiry boundaries, and retry exhaustion. Kill a worker after confirming its assignment and observe another worker finish a new attempt. | 14–20 |
| 4. MVP verification | Scriptable fault demo, team-facing run instructions, and metrics. | Build and pass tests on Linux or WSL2 from a fresh checkout. Demo priority, worker recovery, and coordinator restart. Metrics report outcomes, retries, and expirations. | 7–10 |
| 5. Portfolio polish | Private Docker Compose deployment, fault smoke test, CLI benchmark matrix, operations guide, and project documentation. | Regular and TSan CI pass. Compose starts two workers, preserves results over coordinator restart, and demonstrates lease reassignment after worker kill. Repeated measurements vary worker count, capacity, and task count and record actual environment/results. README and operations docs explain guarantees and limits. | 14–24 |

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
- Use Linux CI during polish. Run ThreadSanitizer across the application targets and process tests.
- Use the Python CLI driver for end-to-end workloads and compare one/two workers, capacity one/two, and multiple task counts. Keep benchmarks separate from correctness tests and record repeated trial details.
- Record submission/completion throughput, p50/p95 end-to-end latency, handler, task count, worker configuration, build, compiler, host environment, and trial count. Treat single-host container results as single-host measurements.

## Optional milestones after polish

| Extension | Acceptance criteria | Focused hours |
| --- | --- | --- |
| Backpressure and draining | Excess submissions receive an overload response. Draining stops new claims and lets active attempts finish or expire by the documented deadline. | 6–10 |
| Idempotency and retry operations | Repeated identical submissions return one task ID. Conflicting payloads are rejected. Backoff bounds are tested and operators can inspect and explicitly redrive dead-letter tasks. | 8–14 |
| DAG execution | Topological ordering detects cycles. Dependents become eligible after prerequisite success and follow a documented failure policy. | 10–18 |
| Scheduling experiments | Tests check resource eligibility and aging behavior. Reproducible mixed workloads compare priority and FIFO task selection and round-robin and least-loaded placement where applicable. | 10–18 |
