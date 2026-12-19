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
