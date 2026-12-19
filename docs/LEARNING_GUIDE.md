# Learning guide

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

Practice testing time-dependent logic with a controllable clock and reproducing failures with separate processes. Learn throughput, latency percentiles, resource utilization, and why comparisons should control execution slots and workload cost. Use Python to drive workloads and Google Benchmark for focused local measurements.

Explain what a single-host Compose benchmark measures, how p99 latency can change while throughput stays flat, and which experiment could show whether the executor or coordinator is the bottleneck.
