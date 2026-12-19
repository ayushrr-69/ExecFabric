# Learning guide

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
