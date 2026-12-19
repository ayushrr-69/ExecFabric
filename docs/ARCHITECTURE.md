# Architecture

## Process boundaries and source of truth

The client CLI, coordinator, and workers are independent processes connected by unary gRPC calls defined in `proto/execfabric.proto`. Workers pull one assignment per free local executor slot. The coordinator is single-instance; SQLite is the durable source of truth for task state. Worker registration sessions and acquisition replay windows are intentionally in memory and are invalidated when the coordinator restarts.

`CoordinatorService` serializes its short database operations with a service mutex and uses SQLite transactions for state changes. It never calls a worker or runs a task handler while holding that mutex or a database transaction. SQLite's `BEGIN IMMEDIATE` makes select-and-claim atomic across coordinator service calls. The queue index orders by descending priority and ascending enqueue sequence.

## Task persistence and lifecycle

Persisted task rows contain identity, handler and payload, priority and enqueue sequence, state, attempt and configured attempt limit, assigned worker and session, lease deadline, timestamps, result and error, and the latest receipt fields. The `completion_receipts` table retains accepted outcomes keyed by task, session and attempt, so identical retries are acknowledged after restart while conflicting repeats are rejected.

| From | To | Cause |
| --- | --- | --- |
| New | `QUEUED` | A valid submission commits. |
| `QUEUED` | `ASSIGNED` | A transaction selects the highest priority eligible task, increments its attempt, records its session and lease, and commits. |
| `ASSIGNED` | `SUCCEEDED` | The matching unexpired attempt reports success and its receipt commits. |
| `ASSIGNED` | `QUEUED` | A retryable handler failure or expired lease occurs while attempts remain. |
| `ASSIGNED` | `FAILED` | Handler failure, lease expiry, or restart reconciliation exhausts the attempt limit. |

The default attempt limit is three; submit callers may select a limit from 1 through 100. A retry consumes a new attempt and moves to the tail of its priority class. Acquisition does a lease sweep before selecting work. A completion checks its assigned session, attempt and deadline in its own transaction, so it cannot win merely because the periodic sweep has not run yet. A stale completion never overwrites the current outcome.

## Worker sessions, leases, and acquisition replay

A worker registers a stable process-instance ID and fixed slot capacity. Registration retries are idempotent within one coordinator lifetime. A durable coordinator epoch increments in the startup transaction and is part of each session ID, so an old session ID cannot be reused after restart while the same database is intact. Heartbeats list attempts that are still executing locally. The coordinator renews only matching session/attempt assignments whose existing lease has not expired, then commits before refreshing its in-memory session-liveness timestamp. The worker removes an attempt from its running set as soon as its handler finishes and places an immutable `{task_id, session_id, attempt, outcome}` report on a separate retry queue. A completed attempt awaiting report acknowledgment is deliberately not heartbeated: if reporting remains unavailable, its lease expires and the coordinator can retry the task under at-least-once semantics. A later attempt has a distinct `(task_id, attempt)` identity, so an older callback cannot read or inherit newer assignment metadata. The coordinator's wall clock sets lease deadlines. A process restart invalidates all prior worker sessions; the worker detects an unauthenticated heartbeat, registers again with the same process identity, and uses the new session for future acquisitions. Reports for old attempts retain their original session and cannot be rewritten to appear current.

Each worker slot uses a monotonically increasing acquisition sequence and stable request ID. The coordinator keeps at most one unacknowledged response per slot plus the latest acknowledgment tombstone. Repeating an unacknowledged acquisition returns the same assignment. Acknowledging it clears the response and advances the sequence. Repeating an acknowledged request returns no task, and a duplicate acknowledgment for the latest sequence is accepted idempotently. Unknown IDs are rejected. These replay records are volatile by design: at coordinator restart, old sessions become invalid and persisted assignments are reconciled to `QUEUED` or `FAILED` before serving requests.

## Failure behavior and delivery semantics

Lease expiry makes an attempt eligible for a later attempt; it does not stop a still-running handler. If a worker finishes but its completion is not committed, another worker can run the task. ExecFabric therefore provides at-least-once task execution, not exactly-once execution or exactly-once side effects. Handlers should be pure or repeat-safe. Accepted completion receipts make coordinator completion reporting idempotent, but cannot make arbitrary external effects transactional.

The worker has separate acquisition, execution, heartbeat, and completion-reporting paths. It carries the exact attempt and session from assignment into an immutable completion report and retries that report unchanged. The reporter classifies accepted, permanently rejected, and retryable reports. It retires only the matching queue head once after the reporting decision; a permanent rejection cannot remove the next report. On bounded shutdown exhaustion it records failure, retires only that unresolved report, and exits nonzero so the lease can be recovered later. Heartbeat transaction errors, including statement preparation failures, roll back and do not refresh in-memory liveness. Lease sweeps use one injected coordinator-clock cutoff for selecting and updating expired rows; row-count checks guard capacity accounting, persisted counters, and lifecycle logs against a divergent sweep. Failed sweeps do not update in-memory capacity counts. During graceful worker shutdown, acquisitions stop first, accepted local work drains while still-running handlers keep their leases, and queued completion reports receive at most six delivery attempts with explicit bounded RPC deadlines. An abrupt worker crash also relies on lease expiration. A coordinator crash preserves committed task rows, then recovers assigned rows and requires worker re-registration. Database failures roll back the affected transaction and RPCs return an error rather than acknowledge uncommitted changes.

This is one coordinator and one local SQLite database. It has no coordinator failover, replicated storage, cross-host database safety, or recovery from database-file loss. Container-based tests on one host verify process boundaries, not multi-machine scalability.

## Local execution

The existing local executor remains independent from gRPC and SQLite. `TaskQueue` owns its priority heap, sequence counter, mutex and condition variable. A fixed-size `ThreadPool` takes accepted tasks, releases queue locks, then invokes `LocalExecutor` callbacks. The handler registry returns a callable copy before user code runs. Handler and completion callback exceptions are contained at the worker boundary.

## RPCs

| RPC | Purpose |
| --- | --- |
| `SubmitTask` | Validate and persist a queued task. |
| `GetTask` | Read persisted state and outcome. |
| `RegisterWorker` | Establish or replay a process session. |
| `AcquireTask` | Transactionally claim one task or return empty. |
| `AcknowledgeAcquisition` | Confirm receipt and bound slot replay state. |
| `Heartbeat` | Verify session liveness and renew matching active leases. |
| `ReportCompletion` | Validate an unexpired attempt and atomically persist its outcome and receipt. |
| `GetMetrics` | Return task-state counts, assignment/retry totals, accepted receipts, expiry/restart recovery counters, current in-memory worker count, summed capacity slots, and outstanding assignments. |

All client RPCs use explicit deadlines. A deadline indicates the caller stopped waiting; it does not prove the coordinator did not commit. Acquisition request IDs and acknowledgment handle this ambiguity. CLI submission does not automatically replay an ambiguous submit.

## Fault verification and observability

The coordinator emits flushed key/value events for committed submission, assignment, completion, retry, lease expiry, duplicate completion receipt, and worker registration transitions. It does not log task payloads. The worker records registration, task acceptance/completion, and bounded-reporting failures. These process logs are diagnostic evidence; SQLite is still authoritative.

`GetMetrics` reads a consistent task-state snapshot while holding the coordinator service mutex. Task counts and attempt/completion totals are derived from SQLite. Lease-expiration and restart-recovery counters are transactionally persisted; registered worker count, summed capacity slots, and outstanding assignments are in-memory and reset after coordinator restart. The retry count is derived as the sum of attempts beyond each task's first attempt. Metrics are snapshots, not a streaming time series or a promise of coordinator health.

The process integration injects a worker kill after local task acceptance, a coordinator kill while an accepted handler is running, lease expiry/reassignment, an exhausted missing-handler task, and a coordinator restart against the same database. It waits for flushed worker event records and polls status/metrics with bounded deadlines. Unit tests use an injected wall-clock source for lease boundaries, avoiding arbitrary sleep-based expiry assertions. CTest itself applies a bounded timeout to the process scenario.

## Guarantees and limitations

Within a single coordinator using the same intact local SQLite file, committed submissions and terminal results survive restart, old sessions are invalidated, eligible assignments are recovered, attempts remain finite, and stale completions are rejected. Transactional claims plus the service lock prevent multiple active assignments for one task. Accepted completion receipts and acquisition request/acknowledgment state preserve their documented idempotency/replay behavior. Worker claim count stays within its registered capacity.

These guarantees do not stop a handler when its lease expires and do not make an external side effect transactional. A task may run multiple times; the system is at-least-once, not exactly-once. A coordinator restart causes an outage while the process returns and workers re-register. There is no coordinator failover, replicated storage, database-file-loss recovery, TLS/authentication, or claim of production-grade reliability. The integration test uses multiple local processes on one Ubuntu host, not multiple machines.

## Security and operations

The native demo binds to loopback. Compose listens inside a private internal network and publishes no host port by default. Both use insecure gRPC credentials, so keep them on a trusted local environment. Before external exposure, add TLS, authenticated worker identities, authorization, request-size and rate limits, and access controls for the SQLite file. Payloads are bounded and should not be logged. Handlers are registered functions; clients cannot submit arbitrary executable code.

## Container deployment and measurement

`compose.yaml` runs a single coordinator plus two independently configured workers on a Docker internal network. It publishes no RPC port. The coordinator's named `coordinator-data` volume contains the SQLite database; worker containers are stateless. The coordinator health check calls `GetMetrics`; worker health checks only establish that the worker process remains alive. SIGTERM reaches the executable directly, and Compose grants a bounded 15-second stop grace period. If a worker cannot drain and report before forced termination, lease expiry and finite attempts govern later recovery.

The CLI benchmark submits and queries tasks through the existing CLI from inside the Compose network. It remains the end-to-end baseline and includes CLI startup and status polling. A second C++ benchmark client reuses one gRPC channel/stub per trial, submits a task batch, and polls results over that same connection. Its registered `benchmark_delay` handler provides a 10 ms controlled delay; `cpu_bound` performs a deterministic 200,000-iteration integer workload. The matrix records submission/completion throughput, p50/p95/p99 latency, workers, per-worker capacity, task count, handler, trial, and individual latency samples. An extended experiment driver records repeated worker/coordinator crash recovery and 100-repeat acquisition/completion checks. The 1,000-task stress case is part of the benchmark matrix. These are single-host experiments and not evidence of multi-host scale. Raw measurements and exact environments live under `benchmarks/results/`; repeated reliability logs are preserved under `docs/logs/reliability/`. No expected or estimated values are presented as observed results.
