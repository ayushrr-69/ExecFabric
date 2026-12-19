# Project progress

## Milestone 1 · Local task execution engine

### Completed

- Added C++20 task values, synchronized handler registration, a priority queue, fixed-size thread pool, local executor, and runnable demo.
- Added GoogleTest and CTest cases covering priority and FIFO ties, queue close and drain, concurrent producers, concurrency limits, handler exceptions, and rejected submissions after shutdown.
- Added an opt-in ThreadSanitizer configuration for Clang and GCC. MSVC reports that it is unsupported.
- Updated the README, architecture, and learning guide with execution flow and build instructions.

### Files changed

- `CMakeLists.txt`, `README.md`, `docs/ARCHITECTURE.md`, `docs/LEARNING_GUIDE.md`, `docs/PROGRESS.md`
- `include/execfabric/task.hpp`, `handler_registry.hpp`, `task_queue.hpp`, `thread_pool.hpp`, `local_executor.hpp`
- `src/core/handler_registry.cpp`, `task_queue.cpp`, `thread_pool.cpp`, `local_executor.cpp`
- `src/cli/local_execution_demo.cpp`
- `tests/task_queue_test.cpp`, `tests/local_executor_test.cpp`

### Verification

- Exact MinGW cause: the installed compiler identifies as GNU 6.3.0 (2016). An elevated configure, `cmake -S . -B build-m1-elevated -G "MinGW Makefiles" -DEXECFABRIC_BUILD_TESTS=OFF`, detected the compiler and ABI, then failed in CMake's `FindThreads` probe: target `cmTC_88e95` requires CXX20, but GNU 6.3.0 does not support that dialect. This compiler is too old for the project's required C++20. The earlier sandboxed configure also could not launch `mingw32-make` and reported `unknown error`; running outside the sandbox exposed the definitive compiler-version failure.
- WSL diagnosis: `wsl --status` returned `Wsl/E_ACCESSDENIED` in the sandbox. The same query outside the sandbox succeeded and identified Ubuntu 22.04, so that denial is due to sandbox permissions. Inside WSL, `g++` and `cmake` are absent. Attempting to start WSL as root to install packages returned `Wsl/E_ACCESSDENIED`, so no local toolchain installation was possible.
- GoogleTest and CTest have not run. CMake cannot configure the C++ project with the installed MinGW compiler, and WSL lacks compiler and CMake packages.
- ThreadSanitizer has not run locally. No benchmark or performance claim is included.
- Added `.github/workflows/ci.yml` with separate Ubuntu 22.04 jobs for configure/build/CTest and ThreadSanitizer configure/build/CTest. These results remain pending until GitHub Actions executes the pushed workflow.

### Known issues and next steps

- Build the project and run CTest using a functioning C++20 Linux or WSL2 toolchain. Verify ThreadSanitizer there.
- Call shutdown sequentially from an external control thread. Concurrent shutdown calls are unsupported because they would join the same thread objects.
- FIFO applies to dequeue order among equal priorities. Parallel tasks can complete in another order. Completion callbacks run on worker threads and must be thread-safe.
- Review the milestone. Distributed execution remains pending approval.
