# Learning guide

This guide collects the concepts needed to read ExecFabric's implementation and tests. Follow each concept into the corresponding source and test rather than treating this as a prerequisite course.

## Threads, ownership, and synchronization

The local executor uses a fixed set of threads that repeatedly take tasks from a shared priority queue. A mutex protects the queue and its enqueue sequence; a condition variable lets idle workers sleep until work arrives or shutdown begins. The queue lock is released before a handler runs, so slow user work does not block producers or other workers. RAII locks and joining threads ensure cleanup happens on normal and exceptional paths.

Priority determines dequeue order; sequence numbers preserve FIFO order for equal priorities. With multiple workers, completion order can differ from dequeue order. Handler and completion callback code runs concurrently and must satisfy the documented thread-safety requirements.

## Processes, RPC, and serialization

Processes have separate memory and fail independently. The CLI, coordinator, and workers exchange Protocol Buffer messages through unary gRPC calls. Workers pull work only when local capacity is available, then report heartbeats and outcomes. Explicit RPC deadlines bound how long a caller waits; a timeout does not prove the server failed to commit the request.

Acquisition request IDs and acknowledgments let a worker retry an ambiguous pull without claiming another task. A worker slot retains the same request identity until it acknowledges the grant. Registration uses a stable process-instance ID so a retry can replay a registration during one coordinator lifetime.

## SQLite transactions and durable state

SQLite stores task rows in a local database file. A transaction groups statements into an all-or-nothing change. Claiming work atomically selects an eligible task, increments its attempt, records the worker session and lease, then commits. If a statement fails, rollback prevents a partially assigned task. The queue index orders by descending priority and ascending enqueue sequence.

Transactions stay short. The coordinator does not execute handlers or make outbound RPCs while holding its service lock or a database transaction. On restart with the same intact database, task records and committed terminal results remain; old worker sessions are invalidated and eligible assignments are reconciled.

## Leases, attempts, and execution semantics

A lease gives one worker attempt temporary authority until a coordinator-controlled deadline. A heartbeat renews only the active attempts the worker is still executing. If the worker disappears or stops renewing, the coordinator can expire the lease and schedule another bounded attempt. Lease expiry does not stop an old handler, so attempts may overlap.

Each completion includes its immutable task, session, and attempt identity. The coordinator rejects an expired or superseded attempt and records accepted completion receipts to make duplicate reports idempotent. This provides at-least-once task execution, not exactly-once external side effects: a handler may repeat work before its first result is committed. Handlers with side effects need their own idempotency strategy.

## Fault testing and observability

Fault injection creates a controlled failure, such as killing a worker after it has accepted a task or restarting the coordinator while a task is assigned. A useful test proves the failure happened, then checks task state, attempt number, capacity, and result. Bounded polling for a specific state is more deterministic than sleeping for a guessed duration.

Structured lifecycle events include task IDs, attempts, sessions, and worker IDs so a run can be followed across processes. They should not include payloads or secrets. SQLite remains authoritative; logs are diagnostic evidence. Metrics combine durable task counts with in-memory worker/session counts, which reset after coordinator restart.

Recovery measurements record the interval from an injected failure to an observed useful outcome. This is not an availability SLO. A single coordinator can preserve task correctness on restart while being temporarily unavailable to clients and workers.

## Containers and network boundaries

Docker packages user-space dependencies but shares the host kernel. Compose gives the coordinator and workers isolated service names and a named SQLite volume. Recreating a container while preserving the volume preserves database state. The default network is internal and no gRPC port is published, but the service uses insecure gRPC credentials; network isolation does not provide encryption or authentication.

Health checks answer a narrow question. A coordinator metrics call confirms it can serve that RPC; a worker process check confirms only that its process is alive. SIGTERM lets a worker stop pulling, drain accepted work, and report pending outcomes within its bounded shutdown policy. A forced stop leaves lease expiry to govern eligible recovery.

## Benchmark interpretation

Submission throughput counts accepted submit calls per second. Completion throughput spans the first submission to observation of the last successful task. End-to-end latency includes RPC, queueing, handler time, reporting, and status polling. The persistent gRPC client avoids per-task CLI startup, but still measures the coordinator and local container path rather than only the executor.

Keep workload, task count, worker count, per-worker capacity, host, compiler, build mode, and trial count with every result. Compare percentiles from the same method and workload. A single-host Compose test does not establish multi-machine scaling, and a finite number of successful trials does not prove production reliability.
