# Learning guide

## Milestone 4 · Verification and observable recovery

### Fault injection

Fault injection deliberately creates a failure at a controlled point: terminate a worker after it owns a task, stop the coordinator while a task is running, or force a database statement to fail. The test should prove that the intended failure happened, then inspect the durable task state and verify the documented response. A fault-injection test is useful only if it distinguishes the injected failure from an ordinary slow operation.

### Failure scenarios and failure models

A failure scenario is a concrete sequence, such as a worker process disappearing after an assignment commits. A failure model states which kinds of faults the design promises to handle. ExecFabric's MVP covers process crashes, RPC/reporting outages, lease expiry, coordinator restart with the same intact SQLite file, and injected database errors. It does not cover disk loss, a corrupt database, coordinator failover, Byzantine behavior, or external handler side effects. Listing the model prevents a passing test from being mistaken for universal reliability.

### Recovery time

Recovery time is measured from a known failure point to a useful recovered condition, such as a replacement attempt reaching `ASSIGNED` or the task becoming terminal. Separate detection time (often lease expiry) from re-execution time (handler runtime and report latency). Poll observable state with a fixed overall deadline; record elapsed time only when actually measured. A test timeout is a bound, not a performance claim.

### Task execution semantics

At-least-once execution means an eligible task can run again if its worker finishes but its result does not commit before lease expiry. Attempt identity prevents the old result from overwriting a newer attempt, but cannot undo a side effect performed by the old handler. At-most-once execution can lose work; exactly-once side effects require cooperation from the external resource, such as an idempotency key or a transaction that includes that side effect. ExecFabric does not promise exactly once.

### Observability and structured logs

Logs record discrete events for people investigating one task: submission, assignment, completion, retry, expiry, and registration. Structured key/value fields such as `event`, `task_id`, `attempt`, `worker_id`, and `session_id` make filtering and correlation possible. Logs should be emitted after the corresponding state change commits where possible, and should not expose task payloads or secrets. Logging is evidence about observed events, not the durable source of truth.

### Metrics and health checks

Metrics summarize current or cumulative system behavior: counts by task state, total accepted tasks, retries, completions, expirations, and current registered workers. A health check answers whether a component can serve a narrow operation; it does not prove that workers can complete tasks or that recovery will succeed. Metrics should identify their snapshot semantics and distinguish durable task-state counts from in-memory session counts.

### Deterministic tests and flaky tests

A deterministic test controls event ordering with barriers, condition variables, test hooks, or polling for a specific state. Fixed sleeps guess that another process reached a point and can fail on a loaded machine or pass without exercising the intended path. Use bounded polling for asynchronous process state, record the last observed state on timeout, and keep one overall deadline so a broken test cannot hang indefinitely. Real crash tests still involve scheduling variation, so assert invariants rather than exact millisecond timing.

### Reliability and availability

Reliability asks whether the system behaves correctly over time and recovers according to its guarantees. Availability asks whether it can answer requests now. A single coordinator restart can preserve task correctness while temporarily making submission and status unavailable. ExecFabric's SQLite recovery improves durability and recovery; it does not remove the coordinator as a single point of availability.

The MVP verification milestone combines focused coordinator tests with separate-process fault scenarios. Read the process script and compare each injected event with task status, attempts, worker capacity, metrics, and structured logs. Treat CI results as evidence for the tested Linux build and scenarios, not as proof of production-grade reliability.

## Milestone 3 · Durable coordinator state and recovery

### Volatile memory and persistent storage

Process memory is fast but disappears when the process exits. A database file survives coordinator restarts and becomes the source of truth for tasks. Worker threads may cache live sessions and capacity, but the coordinator reconstructs task scheduling state from SQLite at startup.

### SQLite and relational database fundamentals

SQLite stores rows in tables inside a local database file. Task IDs are primary keys. Fields such as state, priority, attempt, lease deadline, and result belong in columns so queries and constraints can inspect them. An index over state, descending priority, and enqueue sequence helps select ready work in the intended order. Foreign key-like session references are in-memory identities for this milestone because worker registrations are invalidated at restart.

### Transactions and atomicity

A transaction groups related SQL statements into one all-or-nothing change. Claiming a task must atomically select an eligible row, mark it assigned, increment its attempt, and store its worker session and lease deadline. If any statement fails, rollback prevents partial state such as a task removed from the queue without an owner. Keep transactions short and never run a handler or outbound RPC inside one.

### Leases and lease expiration

A lease grants a worker temporary authority to report one task attempt until a coordinator-controlled deadline. It is not proof that the handler stopped when the deadline passed. A sweep can requeue an expired attempt if retries remain or mark it failed after the attempt limit. Completion must check the deadline itself, even when the sweep has not run yet.

### Heartbeats and session liveness

Workers periodically tell the coordinator that a session is active and renew leases for specific running attempts. The coordinator measures the deadline using its own clock. A heartbeat uses a bounded RPC deadline. Missing heartbeats eventually make the session eligible for lease expiration. At coordinator restart, old sessions are invalid, so workers must register again.

The worker's heartbeat list contains only handlers still executing. The completion callback removes an attempt from that running set and queues an immutable report with its task ID, session ID, attempt number, and outcome. The reporter retries independently. If reporting remains unavailable, that completed attempt no longer renews its lease; expiration can cause a later execution. This prevents a completed-but-unreported task from holding capacity and its lease forever.

### Attempts and stale completion rejection

Each task has a monotonically increasing attempt number. Completion requests carry task ID, session ID, and attempt number. The coordinator accepts a result only when all three still match the active assignment and the lease remains valid. A late result from a timed-out attempt cannot replace a newer attempt's result.

### At-least-once execution and side effects

If a worker finishes work but its completion is not committed, the lease may expire and another worker may execute the task again. This is at-least-once execution. A database transaction can make coordinator state changes atomic, but it cannot atomically include arbitrary external side effects from a handler. Therefore this milestone does not promise exactly-once execution or exactly-once side effects. Demo handlers should be repeat-safe.

### Crash recovery and coordinator restart

The database transaction boundary determines which task transition survived a crash. On startup, the coordinator opens SQLite, invalidates old in-memory worker sessions, and reconciles persisted assignments according to attempt limits. Queued tasks, terminal results, attempts, and completion receipts remain available. Loss of the database file is still loss of task history because there is one local coordinator and one local database.

Read each section alongside the corresponding milestone. Begin with the execution flow, then use the tests to see how the design behaves under concurrency or failure.

## Milestone 1 · Local executor

Learn thread ownership, shared state, critical sections, RAII locks, condition-variable predicates, and priority queues. Follow a task from submission to the heap, then through a pool thread to the handler and its result. Study shutdown before adding networking.

Start with `std::mutex`, `std::condition_variable`, standard thread primitives, and `std::priority_queue`. Explain why the wait predicate includes shutdown, why a handler runs outside the mutex, and why FIFO dequeue order can differ from completion order. Compare the heap's logarithmic insertion and removal with constant-time inspection of the next task.

TaskQueue assigns a monotonically increasing sequence number while holding its mutex. Its condition-variable predicate checks closure and queue availability, which prevents lost wakeups. Closing wakes all threads. Each worker takes one queued task under the lock and calls the executor after unlocking. LocalExecutor catches handler errors and turns them into outcomes; the pool also guards its callback boundary so an unexpected exception cannot end a worker thread.

The registry returns a copy of the handler while holding its own mutex, then the handler runs after lookup returns. This separates registration synchronization from potentially long-running user work. Shutdown closes the queue and joins the fixed worker set, draining tasks accepted before closure.

Run tests with `ctest --test-dir build-m1 --output-on-failure`. On supported Clang or GCC Linux builds, configure with `-DEXECFABRIC_ENABLE_TSAN=ON` to instrument the library and tests with ThreadSanitizer.

## Milestone 2 · Process boundaries

An RPC transfers serialized data across a process or network boundary. Learn Protobuf messages, unary gRPC, request deadlines, and how a worker maps remote attempts to local pool slots. Follow a task from CLI submission through coordinator assignment to worker execution.

Explain why the worker pulls only when it has a slot and what a deadline tells a caller about whether a remote operation happened.

In the distributed implementation, each process has separate memory. The coordinator mutex protects its task map, ready ordering, worker sessions, outstanding capacity, and acquire request receipts. RPC handlers never call workers or execute user code while holding that mutex. A stable pull request ID lets the worker retry an ambiguous RPC and receive the original assignment rather than claim another task. A deadline alone cannot prove the server did not commit a request.

Trace a task from CLI submission through a coordinator record, capacity checked claim, worker LocalExecutor, and completion RPC. Explain why task state disappears on coordinator exit and why duplicate completion handling does not provide failure recovery.

The reliability patch adds explicit acquisition acknowledgment. The grant remains replayable until the worker accepts it locally and acknowledges the request. Each worker slot keeps one unresolved request ID, bounding replay data without expiring a potentially ambiguous grant. Completion reporting runs separately from acquisition and retries the same protobuf report. Shutdown ends pulls, drains accepted work, and gives each queued report a finite delivery window.

## Milestone 3 · Durability and failure

Learn transactions, indexes, time-based leases, attempt identity, and the difference between process liveness and handler progress. Trace a committed task through worker failure, lease expiry, retry, and a stale completion from the earlier attempt.

Explain which operations must commit atomically, why lease expiry can cause duplicate execution, and how attempt validation protects persisted state. Explain what survives a coordinator process restart and what happens if the database is lost.

## Milestones 4 and 5 · Verification and measurement

Practice testing time-dependent logic with a controllable clock and reproducing failures with separate processes. Learn throughput, latency percentiles, resource utilization, and why comparisons should control execution slots and workload cost. Use Python to orchestrate runs and a persistent C++ gRPC client to measure the submission/status path without starting a CLI process for every RPC.

Explain what a single-host Compose benchmark measures, how p99 latency can change while throughput stays flat, and which experiment could show whether the executor or coordinator is the bottleneck. Compare the CLI baseline with the persistent channel client; their measurements have different client startup costs and must not be merged into one series.

### Containers and repeatable deployment

A container packages a process with its user-space dependencies; it still shares the host kernel. Docker Compose gives several independent containers service-name networking, configuration, lifecycle operations, and named volumes. A multistage build keeps compilers and headers out of runtime images. A named volume has a lifecycle separate from containers, so recreating a coordinator can preserve its SQLite file. An internal network limits reachability but does not encrypt gRPC traffic or authenticate peers.

Understand health checks as narrow probes. A coordinator metrics RPC proves the process can serve that call; a worker process check proves only that PID 1 is alive. Graceful SIGTERM gives the worker an opportunity to stop pulls, drain local work, and report results, while a finite container stop deadline bounds shutdown. If that deadline kills a worker, the task lease—not the container runtime—governs reassignment.

### Benchmark method

Submission throughput is accepted tasks divided by the time spent issuing submit calls. Completion throughput is successful tasks divided by elapsed time from the first submission until every result is observed. Per-task end-to-end latency starts before its submit RPC and ends when status polling observes a terminal outcome; in the CLI benchmark it includes per-call process startup, while the persistent gRPC client reuses a process, channel, and stub. Both include RPC, queueing, handler time, and polling. Percentiles describe the observed latency distribution and are not guarantees. Repeated trials and controlled-delay and CPU-bound workloads help separate configuration effects from noise, but a single-host Docker experiment does not represent cross-machine network or storage behavior.

Record the exact commit, host/VM environment, compiler and build type, worker process count and capacity, handler, task count, trial count, and every trial result. Keep correctness suites separate from timing runs. A benchmark that fails correctness checks should not report a successful performance result.

The extended reliability runner repeats the process crash scenario and focused concurrent-claim/duplicate-completion unit tests. Recovery duration is the observed interval from an injected worker/coordinator failure until a later successful task result is visible; it is not an availability SLO. Record failures as well as passes, and do not infer long-term reliability from a finite local repetition count.
