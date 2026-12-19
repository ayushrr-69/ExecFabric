# ExecFabric

ExecFabric is a C++20 distributed batch task scheduler and execution engine in development. Clients will submit jobs to one coordinator. Independent workers will pull jobs, execute registered C++ handlers, and report results. The coordinator will use durable task state and expiring leases to recover eligible work after failures.

## Build the foundation

Linux or WSL2 is the preferred development environment for implementation. The current foundation requires CMake 3.20 or newer. It configures the C++20 defaults for future targets and can be built without a compiler because it contains no C++ targets yet.

```sh
cmake -S . -B build
cmake --build build
```

Milestone 1 will introduce the first executable and tests. Its implementation requires a C++20 compiler and a compatible CMake generator.

## Project documents

- [Requirements](docs/REQUIREMENTS.md)
- [Architecture and failure model](docs/ARCHITECTURE.md)
- [Implementation milestones and acceptance criteria](docs/IMPLEMENTATION_PLAN.md)
- [Learning guide](docs/LEARNING_GUIDE.md)
- [Contributor and agent workflow](AGENTS.md)

The foundation is ready for review. Milestone 1 starts after explicit approval.

## Local execution engine

The Milestone 1 demo runs registered handlers through a fixed-size priority worker pool:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/local_execution_demo
```

GoogleTest is fetched by CMake when it is not installed as a package. For supported Clang or GCC Linux builds, configure with `-DEXECFABRIC_ENABLE_TSAN=ON` to enable ThreadSanitizer.
