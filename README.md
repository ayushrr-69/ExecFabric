# ExecFabric

ExecFabric is a C++20 distributed batch task scheduler and execution engine. Clients submit registered handler tasks to one coordinator. Independent workers pull tasks, execute them in fixed-size thread pools, and report results. The coordinator persists task state in SQLite and uses expiring leases and bounded attempts to recover work after worker or coordinator process failures.

## Build and test

Linux or WSL2 is the preferred development environment. Build requirements are CMake 3.20 or newer and a C++20 compiler.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/local_execution_demo
```

GoogleTest is fetched by CMake when it is not installed as a package. Each CTest case has a 15-second timeout. On supported Clang or GCC Linux builds, configure with `-DEXECFABRIC_ENABLE_TSAN=ON` to enable ThreadSanitizer.

## Project documents

- [Requirements](docs/REQUIREMENTS.md)
- [Architecture and failure model](docs/ARCHITECTURE.md)
- [Implementation milestones and acceptance criteria](docs/IMPLEMENTATION_PLAN.md)
- [Learning guide](docs/LEARNING_GUIDE.md)
- [Development progress and verification results](docs/PROGRESS.md)
- [Contributor and agent workflow](AGENTS.md)

## Distributed execution demo

The coordinator and workers are independent processes. The SQLite database is the durable source of truth for tasks; worker sessions are recreated after coordinator restart. Start each in a separate terminal:

```sh
./build/execfabric_coordinator_server 127.0.0.1:50051 execfabric.db 10000
./build/execfabric_worker 127.0.0.1:50051 worker-a 1
./build/execfabric_worker 127.0.0.1:50051 worker-b 1
./build/execfabric_cli 127.0.0.1:50051 submit echo 5 hello
./build/execfabric_cli 127.0.0.1:50051 status 1
./build/execfabric_cli 127.0.0.1:50051 metrics
```

The optional coordinator arguments are the SQLite database path and lease duration in milliseconds. The CLI accepts an optional task attempt limit (default 3; allowed 1–100): `submit echo 5 hello 5`.

Workers provide `echo`, `slow_echo`, `outage_echo`, and `uppercase` handlers. Query the returned task ID until it reaches a terminal state. Heartbeats renew leases only while handlers are running; a completed task whose result cannot be reported stops renewing and can be retried after lease expiry. Press Ctrl+C in a worker to stop pulling, drain locally accepted work while heartbeating running attempts, then attempt queued completion reports up to six times with bounded RPC deadlines. Tasks therefore execute at least once: a handler can run again if its worker loses the lease before the result commits. The coordinator is a single process and requires its SQLite file to remain available; there is no coordinator failover or exactly-once side-effect guarantee. Debian and Ubuntu builds need SQLite, Protobuf, and gRPC C++ development packages plus the Protobuf gRPC plugin. CI installs them before configuration.

## Reproducible fault and recovery demonstration

Run the same separate-process scenario used by CTest from the repository root:

```sh
python3 tests/distributed_integration.py \
  ./build/execfabric_coordinator_server \
  ./build/execfabric_worker \
  ./build/execfabric_cli
```

The script queues a priority/FIFO batch before starting two workers, waits for registration through metrics, kills a worker after its task is accepted, and verifies lease-based reassignment. It also stops the coordinator while a task is executing, waits for the worker's completion event, restarts the coordinator with the same SQLite file, and checks that a new attempt succeeds. Finally it runs a deliberately unregistered handler to exhaust its attempts, restarts the coordinator, checks durable outcomes, and prints task status and metrics. The script uses bounded polling against CLI status, metrics, and flushed structured worker logs; deadlines fail the test with the last observed state.

`execfabric_cli <address> metrics` reports a snapshot of task states, total assignment attempts, retries, accepted completion receipts, lease expirations, restart recoveries, currently registered workers, total worker capacity slots, and outstanding assignments. The coordinator logs task submission, assignment, completion, retry, expiry, and worker registration as key/value events to stderr. Logs and metrics help explain behavior; SQLite remains the task source of truth.

## Reliability guarantees and limits

The tested guarantees are scoped to the single coordinator and intact local SQLite file: committed submissions and terminal results survive coordinator restart; assigned work is reconciled at restart; lease-expired work is retried up to its attempt limit; stale attempts cannot overwrite newer results; duplicate accepted completion reports are idempotent; and acquisition replay is stable until acknowledged. Workers have fixed capacity, and claims are serialized transactionally.

Execution is at least once for eligible tasks. A handler can execute more than once if its report is not committed before lease expiry. Attempt checks protect coordinator state but cannot roll back external side effects. A coordinator restart causes temporary unavailability; the project does not provide coordinator failover, replication, disk-loss recovery, authenticated network access, or production-grade availability. The multi-process integration uses processes on one Linux host and is not evidence of multi-machine scalability.

