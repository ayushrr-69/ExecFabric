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
```

The optional coordinator arguments are the SQLite database path and lease duration in milliseconds. The CLI accepts an optional task attempt limit (default 3; allowed 1–100): `submit echo 5 hello 5`.

Workers provide `echo`, `slow_echo`, `outage_echo`, and `uppercase` handlers. Query the returned task ID until it reaches a terminal state. Heartbeats renew leases only while handlers are running; a completed task whose result cannot be reported stops renewing and can be retried after lease expiry. Press Ctrl+C in a worker to stop pulling, drain locally accepted work while heartbeating running attempts, then attempt queued completion reports up to six times with bounded RPC deadlines. Tasks therefore execute at least once: a handler can run again if its worker loses the lease before the result commits. The coordinator is a single process and requires its SQLite file to remain available; there is no coordinator failover or exactly-once side-effect guarantee. Debian and Ubuntu builds need SQLite, Protobuf, and gRPC C++ development packages plus the Protobuf gRPC plugin. CI installs them before configuration.
