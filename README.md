# ExecFabric

ExecFabric is a C++20 distributed batch task scheduler and execution engine in development. Clients will submit jobs to one coordinator. Independent workers will pull jobs, execute registered C++ handlers, and report results. The coordinator will use durable task state and expiring leases to recover eligible work after failures.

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

The coordinator and workers are independent processes. Coordinator state is in memory and is lost when it exits. Start each in a separate terminal:

```sh
./build/execfabric_coordinator_server 127.0.0.1:50051
./build/execfabric_worker 127.0.0.1:50051 worker-a 1
./build/execfabric_worker 127.0.0.1:50051 worker-b 1
./build/execfabric_cli 127.0.0.1:50051 submit echo 5 hello
./build/execfabric_cli 127.0.0.1:50051 status 1
```

Workers provide `echo` and `uppercase` handlers. Query the returned task ID until it reaches a terminal state. Press Ctrl+C in a worker to stop pulling, drain tasks already accepted by its local executor, and attempt pending reports up to six times with bounded RPC deadlines. Debian and Ubuntu builds need Protobuf and gRPC C++ development packages plus the Protobuf gRPC plugin. CI installs them before configuration.
