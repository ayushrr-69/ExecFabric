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

- `cmake -S . -B build-m1 -G "MinGW Makefiles" -DEXECFABRIC_BUILD_TESTS=OFF` — blocked during CMake compiler detection. The installed `C:/MinGW/bin/c++.exe` could not compile CMake's probe program and the make invocation returned an unknown error.
- The earlier foundation-only CMake build succeeded, but it did not compile this milestone's C++ sources.
- GoogleTest and CTest have not run because the available C++ toolchain is unusable. WSL reports `Wsl/E_ACCESSDENIED`.
- ThreadSanitizer has not run. No benchmark or performance claim is included.

### Known issues and next steps

- Build the project and run CTest using a functioning C++20 Linux or WSL2 toolchain. Verify ThreadSanitizer there.
- Call shutdown sequentially from an external control thread. Concurrent shutdown calls are unsupported because they would join the same thread objects.
- FIFO applies to dequeue order among equal priorities. Parallel tasks can complete in another order. Completion callbacks run on worker threads and must be thread-safe.
- Review the milestone. Distributed execution remains pending approval.
