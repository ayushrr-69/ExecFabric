# Architecture

## Process and component boundaries

The CLI submits and inspects tasks over gRPC. One coordinator owns scheduling, worker sessions, expiry, metrics, and task state in one local SQLite database. Independent worker processes pull attempts, execute registered handlers in fixed-size C++20 pools, and report outcomes. Protobuf types stay at the RPC boundary. The task model and local executor remain independent of transport and storage.

## Local executor implementation

Task is a value containing ID, priority, handler type, and payload. HandlerRegistry synchronizes registration and lookup, returning a callable copy so its mutex is released before user code runs. TaskQueue owns the priority heap, sequence counter, mutex, and condition variable. Its comparator chooses higher priorities first and lower insertion sequence first for ties. Closing wakes waiters, rejects later pushes, and allows accepted entries to drain.

ThreadPool owns a fixed vector of std::thread objects and closes and joins them on shutdown and destruction. Its callback executes after the queue releases its lock. LocalExecutor adapts queued tasks to registered handlers and sends a TaskOutcome to an optional completion callback. Handler and callback exceptions are contained at the worker boundary.

Submission racing with shutdown is resolved by the queue mutex: a task is either accepted before closure and drained or rejected after closure. Multiple external shutdown callers serialize around worker joins. A thread-local worker marker rejects shutdown from a handler or completion callback with std::logic_error before it can self-join or deadlock against another shutdown caller. The registry must outlive the executor. Handlers and completion callbacks can run simultaneously on different workers and must synchronize shared mutable state. Callback exceptions are contained at the worker boundary and counted by LocalExecutor::completion_failures(). Tasks are dequeued by priority and FIFO ties, while completion order depends on handler duration and worker availability.

SQLite is the distributed ready queue and source of truth. The local executor uses an in-memory heap. The coordinator orders eligible tasks by descending priority and ascending enqueue sequence via a matching database index. A retry receives a new sequence and goes to the tail of its priority class. Workers pull when capacity is available. This policy favors simplicity and can starve low-priority tasks during sustained high-priority traffic.

## Task state

| From | To | Condition |
| --- | --- | --- |
| New | `QUEUED` | A valid submission commits. |
| `QUEUED` | `LEASED` | A pull atomically records a worker session, new attempt number, and lease deadline. The grant consumes an attempt. |
| `LEASED` | `SUCCEEDED` | The active, unexpired attempt reports success and its result commits. |
| `LEASED` | `QUEUED` | The lease expires or the attempt reports a retryable failure with attempts remaining. |
| `LEASED` | `FAILED` | The handler reports permanent failure or recovery exhausts the attempt budget. |

Terminal states remain stable. Retain the latest accepted completion receipt so a duplicate report can be acknowledged while that receipt is available. Validate session, attempt number, and expiration before accepting a new result. A stale report leaves the task unchanged.

## RPC contract

| RPC | Purpose |
| --- | --- |
| `SubmitTask`, `GetTask`, `GetMetrics` | Accept validated work, return task status, and expose a small metrics snapshot. |
| `RegisterWorker` | Establish a session for a worker process instance and its fixed slot count. Repeating registration returns its existing live session. |
| `Heartbeat` | Refresh session liveness and renew matching active leases up to an absolute attempt deadline. |
| `AcquireTask` | Claim one eligible task for one free slot or return an empty response. Reconcile outstanding grants after an ambiguous timeout before claiming more work. |
| `ReportCompletion` | Commit or reject an outcome identified by task, session, and attempt. Acknowledge after commit. |

Start with unary RPCs and explicit deadlines. Use coordinator time for lease checks and a monotonic clock for worker-side intervals. A submit timeout leaves acceptance uncertain. The MVP CLI surfaces the ambiguity and avoids automatic replay.

## Synchronization and storage

The executor protects its queue and shutdown flag with a mutex and uses a condition variable to wait for work. Workers release the queue mutex before calling a handler. The local executor drains accepted work and joins its threads. Distributed control activity stays separate from handler threads so a saturated pool can continue to heartbeat.

The first coordinator serializes state operations with one mutex and one SQLite connection. Keep lock scopes and transactions short, and keep sleeps, outbound network calls, and handlers outside them. Persist task identity, type, priority, enqueue sequence, payload, state, attempt limit and count, current owner and deadlines, timestamps, result or error, and the latest accepted completion receipt. Start with the default SQLite rollback journal. Use transactions for claims and lifecycle transitions and add indexes for ready ordering and lease expiry.

## Recovery and deployment limits

- Worker failure stops renewal. A periodic expiry sweep requeues or terminates the task. Completion checks expiration independently of the sweep.
- A hung handler eventually loses its lease at the absolute attempt deadline. It still occupies its worker thread until it returns or the worker process is restarted.
- On coordinator restart, invalidate old worker sessions and resolve their outstanding leases before serving traffic. Workers re-register. Queued and terminal tasks survive when the database is intact.
- A failed database write rolls back. The coordinator returns an error instead of acknowledging uncommitted state.
- A lease controls which attempt may write coordinator state. Earlier attempts can continue to execute and may duplicate handler effects. Use pure or repeat-safe demo handlers.
- Coordinator downtime pauses scheduling and status. Host or database loss requires restoring the coordinator and its data. A single-host Compose deployment exercises process boundaries on one machine.

## Security and observability

Default to loopback with private Compose networking for the multi-container demo. Validate handler types, priorities, and message sizes. Bind values in prepared SQLite statements, restrict access to the database file, and keep payloads out of logs. A worker session participates in attempt validation. Deployments outside the trusted environment require transport security, authenticated identities, role-based operation authorization, and rate limits.

Expose basic counters for outcomes, retries, and lease expirations. Include task IDs, attempt numbers, and transition reasons in structured logs.
