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
- GitHub Actions run 1 for commit `cdde0e71b84c3e19dea8d863323ceaef239e9fcd` completed successfully on Ubuntu 22.04 with GNU 11.4.0. The regular configure, build, and CTest steps all succeeded. CTest reported 5/5 tests passed, 0 failed, total test time 0.09 seconds.
- The separate ThreadSanitizer configure, build, and CTest steps also succeeded for that commit. CTest reported 5/5 tests passed, 0 failed, total test time 0.26 seconds. No ThreadSanitizer diagnostics were emitted.
- WSL was usable for inspection outside the sandbox, which reported Ubuntu 22.04. It has no `g++` or `cmake` installed. Starting WSL as root for package installation remains blocked by `Wsl/E_ACCESSDENIED`; local test runs therefore remain unavailable.
- No benchmark or performance claim is included.
- CI run: https://github.com/ayushrr-69/ExecFabric/actions/runs/50462099259

### Known issues and next steps

- Build the project and run CTest using a functioning C++20 Linux or WSL2 toolchain. Verify ThreadSanitizer there.
- Resolved in review corrections: external shutdown calls serialize safely, and worker initiated shutdown is rejected to prevent self-join.
- FIFO applies to dequeue order among equal priorities. Parallel tasks can complete in another order. Completion callbacks run on worker threads and must be thread-safe.
- Review the milestone. Distributed execution remains pending approval.

## Targeted Milestone 1 review corrections

- Commit `c509625d3f20c68d658395d0e62ad7ddc9658fef` added registry lifetime enforcement, serialized concurrent external shutdown, worker self-shutdown rejection, callback failure counting, deterministic concurrency tests, and 15-second CTest timeouts. It also removed stale foundation wording from the README and linked this progress log.
- The first CI attempt for that patch exposed a test compile error in both jobs: `tests/local_executor_test.cpp:22:52: error: use of deleted function ‘execfabric::LocalExecutor::LocalExecutor(std::size_t, execfabric::HandlerRegistry&&, execfabric::LocalExecutor::Completion)’`. The negative runtime construction assertion attempted to compile a deliberately deleted overload. Replace it with a compile-time `std::is_constructible_v` assertion and rerun both jobs.
- Commit `c394cea98223d592e7fa59689ca47a9bba0c003a` replaces that invalid runtime assertion with a compile-time constructibility check.
- GitHub Actions run 4 for commit `c394cea98223d592e7fa59689ca47a9bba0c003a` passed both jobs on Ubuntu 22.04 with GNU 11.4.0. Regular CTest passed 10/10 tests, 0 failed, total 0.14 seconds. ThreadSanitizer CTest passed 10/10 tests, 0 failed, total 0.26 seconds, with no sanitizer diagnostics. This includes tests for concurrent submission racing shutdown, exactly one completion per accepted normal task, observable callback exceptions and worker survival, zero workers, concurrent external shutdown, and rejection of worker initiated shutdown.
- The first correction commit's CI failed due to the deleted-overload test compilation issue noted above. The subsequent commit fixes it and is the passing verification result.
- CI run: https://github.com/ayushrr-69/ExecFabric/actions/runs/50462958295

The original milestone review approved commit `f87df84690a224668a132b406016d4cf7a4f03ed`. Later review fixes reject const and non-const temporary registries and include `<stdexcept>` directly in local_executor.cpp.

## Milestone 2 · Distributed execution

### In progress

- Added a Protobuf unary gRPC contract for submit, status, worker registration, task acquisition, and completion.
- Added coordinator, worker, and CLI executables. Coordinator state and worker sessions are process-local and volatile. The coordinator is one process and does not recover work after restart.
- Added session capacity tracking, priority/FIFO assignment, acquire request ID replay, and idempotent completion checks.
- Workers reuse LocalExecutor. Their acquisition retries retain the same request ID after deadline or unavailable errors.
- Added direct coordinator tests and a Python multi-process integration test that starts one coordinator and two one-slot workers, submits tasks through the CLI, and verifies completion by both workers.
- CI installs gRPC and Protobuf build packages.

### Verification

- The first GitHub Actions run failed at CMake configuration because Ubuntu 22.04's gRPC development packages do not provide `gRPCConfig.cmake`. CMake reported `Could not find a package configuration file provided by "gRPC"`.
- CMake discovery was changed to use pkg-config's `grpc++` imported target and locate `grpc_cpp_plugin` from PATH.
- GitHub Actions run 8 for commit `358d6d3cff9875bd767231b9e24c7ecf7f9ec1f4` passed both jobs on Ubuntu 22.04. Regular build and CTest passed 14/14, 0 failures, 2.54 seconds total. ThreadSanitizer build and CTest passed 14/14, 0 failures, 3.63 seconds total, with no reported sanitizer diagnostics.
- The multiprocess integration test passed in both jobs (2.39 seconds regular, 3.21 seconds sanitizer). It launched one coordinator and two one-slot workers, submitted eight tasks through the CLI, polled results, and verified that both workers received work.
- Direct tests passed for unique concurrent claims, worker capacity, duplicate and conflicting completions, and acquisition request replay. Existing Milestone 1 tests also passed.
- CI run: https://github.com/ayushrr-69/ExecFabric/actions/runs/50464319925
- Local Windows compilation remains unavailable because MinGW is GCC 6.3.0. WSL package installation remains blocked. Hosted Ubuntu CI provides the recorded compilation and runtime verification.

## Milestone 2 reliability review patch

- Acquisition replay entries now have an explicit acknowledgment RPC. Worker slots keep their request ID through ambiguous acquire outcomes and do not advance to a new request until the response is acknowledged.
- Worker registration uses a stable per-process instance ID and returns the same session for identical retries. Conflicting settings for the same instance are rejected.
- Worker completion records preserve attempt identity and are queued independently from acquisition. Transient report failures are retried with the original protobuf request. Shutdown drains assigned local work and uses a six-attempt bounded report delivery policy.
- ThreadSanitizer flags now cover the coordinator service/server, worker, and CLI application targets as well as local executor and tests.
- Initial validation found Ubuntu's prebuilt, unsanitized gRPC library emitted ThreadSanitizer reports in gRPC transport internals and protobuf request handling during process teardown. CMake now uses `TSAN_OPTIONS=ignore_noninstrumented_modules=1` for TSan tests. All ExecFabric coordinator, worker, CLI, coordinator service, executor, and test targets remain compiled with ThreadSanitizer.
- A first graceful-shutdown integration attempt completed its short task before the status poll observed ASSIGNED under TSan. The test now uses a dedicated 1.5 second `slow_echo` handler to hold an assigned task during SIGTERM.
- GitHub Actions run 13 for commit `f65f8f8bc48cfce8046a8cf9d0a024ec165fae62` passed regular CTest 15/15, 0 failed, total 3.72 seconds. ThreadSanitizer CTest passed 15/15, 0 failed, total 23.51 seconds. The multi-process integration, including worker shutdown drain, passed in 3.63 seconds regular and 22.81 seconds under TSan.
- CI run: https://github.com/ayushrr-69/ExecFabric/actions/runs/50466470959
- The suite confirms duplicate report idempotency and exact outcome replay by repeating the identical completion request against the coordinator service. It does not inject packet loss into the real network transport.

## Final acquisition invariant correction

- Per-worker-slot monotonically increasing acquisition sequences replace the unbounded request replay map. Each slot retains only its active response and latest acknowledgment tombstone.
- A repeated acknowledged request returns an empty response and cannot allocate work. Duplicate acknowledgment of the latest sequence succeeds idempotently. Unknown acknowledgment IDs return NOT_FOUND.
- The worker retries registration a bounded number of times using one process instance ID, and returns a failing exit status if completion delivery is unsuccessful at graceful shutdown.
- Corrected architecture state transitions and attempt semantics. The current in-memory task state uses QUEUED, ASSIGNED, SUCCEEDED, and FAILED. Lease-based reassignment remains future work.
- GitHub Actions run 15 for commit `bd679d55e30aea96aba34c44c3006247bcfe7171` passed regular CTest 15/15, 0 failed, total 3.82 seconds, and ThreadSanitizer CTest 15/15, 0 failed, total 23.19 seconds. The multiprocess SIGTERM drain test passed in 3.61 seconds regular and 22.77 seconds under TSan.
- CI run: https://github.com/ayushrr-69/ExecFabric/actions/runs/50467369899

### Milestone 2 limitations at approval

- At the approved Milestone 2 boundary, coordinator task/session/assignment state was volatile and worker loss could leave tasks assigned. Milestone 3 is implementing durable task state and lease-based recovery; see the current milestone section below.
- The worker supports registered demo handlers (`echo`, `slow_echo`, and `uppercase`). DAG scheduling and a dashboard remain out of scope.

## Milestone 3 · Durable coordinator state and failure recovery

### Implementation

- Added SQLite as the coordinator's task source of truth. Submission, assignment, completion state, result/error, attempt limit, lease, and completion receipts are persisted. Task acquisition uses a transaction and the priority/FIFO index.
- Coordinator startup reconciles persisted assignments before serving traffic: eligible attempts return to `QUEUED`, and exhausted attempts become `FAILED`. Old in-memory worker sessions are invalidated; workers detect this through heartbeats and register again using their stable process-instance identity.
- Added coordinator-controlled leases, periodic expiration, active-attempt heartbeat renewal, attempt-limit enforcement, stale completion checks against the lease deadline, and a durable completion-receipt table.
- Preserved per-slot acquisition sequences, stable request IDs, bounded replay state, idempotent acknowledgment, worker capacity tracking, and the existing LocalExecutor.
- Coordinator executable accepts optional database path and lease-duration arguments. CLI task submission accepts an optional attempt limit (default 3, range 1–100).
- Added unit coverage for durable task recovery and terminal outcomes, lease expiry and reassignment, stale report rejection, attempt exhaustion, and injected SQLite write failure. Extended the process integration to kill an assigned worker and restart the coordinator against the same database.
- Updated README, architecture, and learning guide. The learning guide introduces all eight requested durability and recovery concepts.

### Verification

- Local Windows CMake configuration was attempted. It is blocked because the selected generator invokes `nmake`, which is not installed (`Running 'nmake' '-?' failed: no such file or directory`). WSL remains inaccessible in this sandbox (`Wsl/E_ACCESSDENIED`). This is an environment limitation; it does not verify compilation.
- GitHub Actions run 17 for commit `ecdc197c434f3a139fdbdfeb66c7cfb85292519d` built both regular and ThreadSanitizer targets successfully. Both CTest jobs then failed on two assertions: the replay test expected `RESOURCE_EXHAUSTED` instead of a successful empty assignment when capacity is full, and terminal task status no longer showed the worker because completion cleared `worker_id`. The test now checks the empty assignment and completion preserves the final worker ID. Reverification on the follow-up commit is pending.
- GitHub Actions run 18 for commit `304e04cabf3e65a3664a4d801598a73fb8641fee` built both configurations. ThreadSanitizer CTest passed 20/20 (34.85 seconds). Regular CTest passed 19/20; its process integration timed out waiting for the surviving worker to claim a task after killing an assigned worker (task remained `QUEUED` for five seconds). The integration now registers a fresh recovery worker after the crash so the lease-expiry and reassignment check does not depend on an unrelated worker slot's history. This correction is being verified in the next run.
- Linux regular and ThreadSanitizer workflows have been updated to install SQLite development headers. A passing result for the final commit is pending hosted CI; no passing result is claimed yet.
- Benchmarking has not been run; no performance results are claimed.

### Current limitations and review notes

- Coordinator worker sessions and acquisition replay records are intentionally volatile and are invalidated at coordinator restart. Persisted tasks and receipts remain durable.
- This remains a single-coordinator, single-host SQLite design. It does not provide coordinator failover, replicated storage, exactly-once execution, or exactly-once side effects.
- Lease expiry cannot stop a handler that is still running. The handler may overlap with a later attempt, so registered handlers should be repeat-safe.
- Milestone 3 implementation is complete and awaiting independent review. Do not start Milestone 4 before that review.

### Final verification

- GitHub Actions run 19 for commit `04aa90e5da101d79f22c80ab14c0d15fd254df11` passed both Ubuntu 22.04 jobs. Regular configure/build succeeded and CTest passed 20/20 in 5.28 seconds. ThreadSanitizer configure/build succeeded and CTest passed 20/20 in 34.00 seconds, with no sanitizer diagnostics reported.
- The passing process integration used one coordinator and two initial workers, submitted and queried CLI tasks, killed the worker holding a task, registered a replacement process, verified lease-based reassignment and completion, restarted the coordinator with the same SQLite database, and verified terminal results remained available.
- GitHub Actions run 20 verified documentation commit `1f82f542c3177da1c70d842ae5223d271862c51c`: regular build and CTest passed 20/20 in 5.39 seconds; ThreadSanitizer build and CTest passed 20/20 in 34.08 seconds, with no sanitizer diagnostics reported. Both jobs verified the full source tree and the updated progress log.

## Milestone 3 focused correctness review

### Corrections in progress

- Heartbeat transactions now roll back on statement preparation, execution, and commit failures. Session liveness timestamps update only after a successful commit. Lease expiration returns an error to acquisition and the periodic coordinator loop logs failures; in-memory capacity changes happen only after commit.
- Local tasks and outcomes carry their attempt number. Worker execution and completion reporting are keyed by `(task_id, attempt)` and retain the original session. Completion moves an attempt out of the running-heartbeat set into a separate immutable report queue, allowing an unreported completed task's lease to expire. Per-slot running work also remains counted locally when coordinator sessions reset.
- Added deterministic tests for attempt propagation, lease-expired overlapping attempts, coordinator restart stale-report rejection, heartbeat rollback/liveness, statement-preparation rollback, lease-sweep database errors, and capacity after stale completions. Process integration now makes a task finish while the coordinator is unavailable, then checks recovery as attempt 2.
- GitHub Actions run 22 for commit `78fd2f77d3bd2972ef077711a636c0062d436789` built regular and ThreadSanitizer targets. Both CTest suites passed the 24 unit tests; the integration test failed when its first status RPC raced the restarted coordinator's listener startup. The integration now waits for its TCP listener before issuing status queries; that check still times out and fails if the coordinator does not become available.
- GitHub Actions run 23 for commit `b0c717e5466803bfd623a6d9391b3033186b9b3f` built both configurations and again passed all 24 unit tests. The integration exposed session-ID reuse across coordinator restart: the counter restarted at one, so workers could treat an old session as valid instead of re-registering and resetting acquisition sequences. Regular CTest left the recovered task queued at attempt 1; TSan CTest observed a successful attempt 1, so that run did not establish the intended report-outage retry. The coordinator now increments a persisted epoch transactionally and includes it in session IDs; the outage scenario also waits for the worker to enter its handler before stopping the coordinator. Both jobs' CTest integrations require rerun.
- GitHub Actions run 24 for commit `375b7a08a5a5a89230125f78dd0bc3572af473b6` verified the durable epoch build and restart-session unit test. Regular CTest passed 25/25 in 10.00 seconds. ThreadSanitizer CTest passed 24/25 in 27.18 seconds; the outage integration observed attempt 1 succeed, showing that graceful coordinator SIGTERM could let the pending RPC finish before process shutdown. The outage test now uses an abrupt coordinator kill to guarantee the report is unavailable until after restart; all result and attempt assertions remain in place.
- GitHub Actions run 25 for commit `197d750c9e4400fe01f6b846f085e9a8a632dd24` passed regular CTest 25/25 in 10.56 seconds. ThreadSanitizer CTest passed 24/25 in 24.61 seconds; the integration still observed attempt 1 succeed, so the original 1.5-second handler did not provide a reliable outage window under the test load. The recovery case now uses a dedicated five-second handler, explicitly waits for its assignment, then kills the coordinator. The test still requires the recovered result to be attempt 2.
- GitHub Actions run 26 for commit `9137ad58bdd66e13ee62a6422d44e45daecf744b` passed ThreadSanitizer CTest 25/25 in 45.47 seconds. Regular CTest passed 24/25 but the process integration left the killed-worker task queued at attempt 2 after its eight-second observation window; its 600 ms lease was too sensitive to timing under regular test load. The recovery test now uses a two-second lease and a twelve-second bounded observation window. The integration CTest timeout is increased to 60 seconds to accommodate the deliberate long-handler crash/restart scenario under TSan.
- GitHub Actions run 27 verified commit `f798b74512fecf537544100d5fb1fb60dd60586b`. Regular configure/build succeeded and CTest passed 25/25 in 15.03 seconds. ThreadSanitizer configure/build succeeded and CTest passed 25/25 in 46.17 seconds, with no sanitizer diagnostics. The process crash, lease-expiry reassignment, and coordinator restart integration passed in both jobs (14.40 seconds regular; 45.08 seconds under TSan). The integration has a bounded 60-second CTest timeout.

## Milestone 4 · MVP verification and fault tolerance

### Implemented

- Added deterministic wall-clock injection for coordinator lease tests. Added restart coverage for queued, assigned, succeeded, and failed tasks; metrics and capacity assertions; and retained concurrent-claim, duplicate acquisition/completion, transaction rollback, stale-attempt, and retry-exhaustion tests.
- Added the `GetMetrics` RPC and CLI command. It reports task-state counts, total attempts and derived retries, accepted completion receipts, durable lease-expiration and restart-recovery counters, and volatile registered-worker, capacity-slot, and outstanding-assignment snapshots.
- Added flushed key/value lifecycle logs without payloads. The coordinator logs submission, assignment, completion, retry, expiry, duplicate completion receipt, worker registration, and startup recovery. Workers log registration, task acceptance/completion, and report-delivery exhaustion.
- Extended `tests/distributed_integration.py` into a reproducible demo. It verifies priority/FIFO assignment order and two-worker execution, kills a worker after task acceptance, stops the coordinator during a running handler, verifies recovery and attempt exhaustion, restarts the coordinator, and checks CLI metrics and durable results. It waits on RPC state and flushed log events with bounded polling. The CTest process-test timeout is 100 seconds for the instrumented run.
- Updated README, architecture, requirements, and learning guide. ADR 0007 records metrics semantics and the fault-test design.

### Verification

- Local Windows configuration (`cmake -S . -B build-m4 -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Debug`) failed during CMake's trivial compiler probe: `C:/MinGW/bin/c++.exe` could not compile the probe, and `mingw32-make` returned `unknown error`. Local Windows compilation and testing were therefore unavailable; verification was performed on hosted Ubuntu.
- Initial hosted runs caught a `-Werror=dangling-else` test compile error, CLI argument type errors, an incorrect expected-state set for the deliberately failed task, and a TSan process-test timeout. The issues were fixed without disabling tests or dropping the failure assertions.
- GitHub Actions run 35 verified implementation commit `4bb2b6292832ba9c164327755f4d74a166ea8bbf`: regular CTest 26/26 in 20.93 seconds, including process integration in 20.15 seconds; ThreadSanitizer CTest 26/26 in 68.17 seconds, including process integration in 66.63 seconds, with no sanitizer diagnostics.
- GitHub Actions run 36 verified the final documentation commit `6fc27c43439917c127536c1ba27e6b4fd856ae87`: regular CTest 26/26 in 19.31 seconds, including process integration in 18.63 seconds; ThreadSanitizer CTest 26/26 in 68.39 seconds, including process integration in 67.10 seconds, with no sanitizer diagnostics.

### Limitations and handoff

- The demo uses independent processes on one Ubuntu host. It does not establish multi-machine scalability or production-grade reliability.
- The coordinator is a single point of availability with one local SQLite database. Execution remains at least once; stale attempts cannot overwrite coordinator state, but external effects are not exactly once.
- Milestone 4 was independently approved at commit `97c094c95ffb8e6a7ea16dac2e252d690324ac91`; Milestone 5 is in progress.

## Milestone 5 · Deployment, benchmarking, and final documentation

### Implemented

- Added multistage Ubuntu 22.04 C++20 Dockerfiles for coordinator and worker. Runtime images run as non-root; coordinator image includes the CLI for private-network health checks and operations.
- Added a Compose deployment with one coordinator, two separately configured workers, private internal network, configurable capacity and lease duration, health checks, a named persistent SQLite volume, and bounded SIGTERM grace periods. No ports are published.
- Added an isolated Compose smoke test covering execution by both workers, committed-result persistence over coordinator restart, and worker process termination followed by lease-based reassignment.
- Added a Python CLI/gRPC benchmark matrix with controlled `echo` work. It varies one/two workers, capacity one/two, task counts, and repeated trials; reports submission/completion throughput and end-to-end p50/p95 latency.
- Expanded README, architecture, requirements, and learning materials; added operations troubleshooting and ADR 0008 describing deployment and benchmark tradeoffs.

### Verification

- Local Docker Compose verification is unavailable in this Windows workspace: the `docker` and `docker-compose` commands are not installed. Local native C++ verification is also unavailable here; MinGW compiler probing and WSL access were previously blocked. Hosted Ubuntu CI is configured to run all supported build, test, deployment, and benchmark checks.
- `git diff --check` passed for the current changes. Python syntax checking could not run locally because the `python.exe`/`python3.exe` entries resolve to unavailable Windows Store aliases.
- GitHub Actions run 39 (`fb330ecbb02509e7254fd541b60018796782a16e`) did not create jobs because the first GitHub API upload was truncated. The files were re-uploaded as complete UTF-8 blobs before build verification.
- GitHub Actions run 40 caught one intermittent ThreadSanitizer process-integration failure: four short tasks were not a deterministic way to require both workers to execute. The test now submits two four-second tasks to capacity-one workers and waits for each worker's flushed accepted-task event before checking distinct ownership. No assertions were removed or relaxed.
- GitHub Actions run 41 for benchmark-source commit `b6da88bbe26384664fb126808d23573b43241ee6` passed regular CTest 26/26 in 22.87 seconds and ThreadSanitizer CTest 26/26 in 66.82 seconds, with no sanitizer diagnostics. Its Docker Compose smoke test and benchmark matrix also passed. Worker ownership order differed across runs, so the smoke verifies actual ownership instead of assuming which worker gets a specific task.
- GitHub Actions run 42 for documentation commit `9ccd36a0774ecd0ad965bb8f463c351877dacf89` passed regular and ThreadSanitizer CTest 26/26 each, with no sanitizer diagnostics, but Compose smoke stopped at a result assertion that incorrectly assumed which worker received each task. The scheduler correctly used the opposite valid mapping. The test now checks that both workers own a result and that each result matches the worker and payload actually associated with that task. The benchmark step was skipped after this smoke-test failure; no run-42 Docker or benchmark pass is claimed.

#### Observed benchmark results

The run used GitHub-hosted Ubuntu 22.04.5, Linux `6.8.0-1077-azure`, x86_64, two vCPUs reported as AMD EPYC 7763 64-Core Processor; benchmark containers used Ubuntu 22.04, GCC 11.4.0, CMake 3.22.1, and Release configuration. The Python driver was 3.10.12. Each row is from run 43 (commit `3923dc29ed3ebd9d05f6f7ea68147c3fe3cb2556`) and is the median of two trials using the registered `echo` handler (150 ms controlled delay); submission throughput covers serial CLI submit calls, completion throughput spans first submission until all results were observed, and per-task latency includes submit, status polling, and CLI startup. Percentiles are the median of the two per-trial percentiles.

| Workers | Capacity per worker | Tasks per trial | Submission tasks/s | Completion tasks/s | p50 latency (ms) | p95 latency (ms) |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 1 | 10 | 7.316 | 3.697 | 1495.400 | 1502.796 |
| 1 | 1 | 25 | 7.405 | 3.705 | 3513.316 | 3541.513 |
| 1 | 2 | 10 | 7.403 | 3.733 | 1474.823 | 1489.345 |
| 1 | 2 | 25 | 7.322 | 3.688 | 3527.912 | 3579.119 |
| 2 | 1 | 10 | 7.273 | 3.635 | 1518.673 | 1533.233 |
| 2 | 1 | 25 | 7.288 | 3.676 | 3549.706 | 3586.529 |
| 2 | 2 | 10 | 7.239 | 3.611 | 1512.901 | 1547.769 |
| 2 | 2 | 25 | 7.187 | 3.630 | 3598.849 | 3646.745 |

The measurements separate little across worker configurations. The harness starts a CLI process for each submit and each status query, so client and polling overhead materially limits what this run can say about worker scaling. These are observed single-host container results, not multi-machine scaling evidence or a performance-improvement claim. Reproduce using `python3 benchmarks/run_compose_benchmarks.py --task-counts 10,25 --workers 1,2 --capacities 1,2 --trials 2`.

- Run 43 details: https://github.com/ayushrr-69/ExecFabric/actions/runs/50503523224
- GitHub Actions run 43 verified commit `3923dc29ed3ebd9d05f6f7ea68147c3fe3cb2556`: regular CTest 26/26 in 22.82 seconds and ThreadSanitizer CTest 26/26 in 63.19 seconds, with no sanitizer diagnostics. Compose smoke passed with one successful task on each worker, preserved both results after coordinator restart, then recovered a killed worker's assignment as attempt 2 on the surviving worker. The benchmark matrix passed across all eight configurations.

### Limitations

- Images use the Ubuntu 22.04 release tag and current Ubuntu package repositories. This is a stable build family, not a bit-for-bit pinned image; apt snapshot/package versions and base image digest are not locked.
- Compose demonstrates separate processes on one host only. It does not demonstrate multi-machine scaling, coordinator failover, authenticated transport, or production-grade availability.
- Benchmark timings include CLI invocation, gRPC calls, status polling, and local container overhead. They are not executor-only microbenchmarks.

## Final milestone · Portfolio polish and empirical verification

### Implemented on `cfd9d218e0c8f157d286ea5fb081f79db1f0ac34`

- Added a persistent-channel C++ gRPC benchmark client and Python matrix runner. The runner varies 100, 500, and 1,000 tasks; one, two, and four workers; per-worker capacity one and four; and the 10 ms controlled-delay and fixed-loop CPU-bound registered handlers. It saves individual trial records, per-task latency samples, environment metadata, summary medians, and derived comparison charts.
- The benchmark runner now restarts its isolated coordinator between worker configurations. This clears volatile sessions left by stopped containers while preserving that isolated project's SQLite file; old sessions can no longer inflate worker capacity or accept claims during the next configuration.
- Added repeatable extended fault experiments and recovery-duration output, plus tests for single-head completion-report retirement and lease-sweep cutoff/accounting consistency.
- Corrected completion reporting to classify acknowledgement, permanent rejection, and retryable failure, retire only the report matching the queue head, and return a failure exit code if bounded shutdown delivery is exhausted.
- Added a checked-in Compose fault-demo log, architecture SVG, benchmark charts, operational/troubleshooting notes, demo-recording steps, and suggested portfolio metadata. No repository settings or license were changed.

### Local verification

- Docker Desktop is running Linux containers locally: Docker 29.10.2, Compose 5.8.1, Linux engine with 16 CPUs and 8,130,854,912 bytes reported memory. The host is Windows 11 Home 10.0.26300 with WSL2, a 13th Gen Intel Core i7-13620H, 16 logical CPUs, and 15.63 GiB visible memory. WSL reports Python 3.10.12.
- Rebuilt the coordinator and worker images from the committed source. The isolated Compose demo passed: two distinct workers executed submitted work; committed results survived coordinator restart; killing the task-owning worker caused lease expiry and successful attempt-2 reassignment. The checked-in [demo log](../assets/demos/compose-fault-demo.log) includes final metrics and lifecycle events. The smoke test used a separate Compose project and volume and cleaned them up.
- Rebuilt the regular Ubuntu test image from the same source commit. CTest passed **30/30** in 24.15 seconds, including the process integration in 22.83 seconds.
- The local ThreadSanitizer image built, but its test process cannot run under this Docker Desktop/WSL2 environment. The exact runtime error was `FATAL: ThreadSanitizer: unexpected memory mapping 0x751292cae000-0x751293100000` (CTest test-discovery process exit 66). This is an environment/runtime limitation, not a passing local sanitizer result. Hosted Ubuntu verification passed as recorded below.
- The persistent gRPC benchmark completed **180/180 trials** (five trials for every one of 36 combinations). Machine/build details and raw per-trial latency samples are in [`metadata.json`](../benchmarks/results/20261219T182103Z-cfd9d21-local/metadata.json) and [`raw.csv`](../benchmarks/results/20261219T182103Z-cfd9d21-local/raw.csv). For 1,000 `benchmark_delay` tasks, median completion throughput ranged from 17.58 tasks/s (one worker, capacity one) to 60.90 tasks/s (one worker, capacity four); four workers at capacity one measured 57.92 tasks/s. For 1,000 `cpu_bound` tasks, medians ranged from 25.78 tasks/s (one worker, capacity one) to 65.09 tasks/s (two workers, capacity one). Increasing worker slots did not improve every configuration; the local system path has polling and client overhead. These single-host results do not establish multi-machine scaling or a broad performance improvement.
- The extended fault-repetition run completed **20/20** process-level integrations. Each repetition exercised both worker-crash lease recovery and coordinator-crash/restart recovery. Median time from worker termination to observing the successful recovered outcome was **6.062 seconds**; coordinator crash to successful task observation was **10.481 seconds**. These local measurements include configured lease/restart delay and are not availability targets.
- Repeated the concurrent-claim test **100/100** times and duplicate-completion/stale-report test **100/100** times. The full benchmark matrix separately completed the 1,000-task CPU workload with four workers at capacity four in **5/5** trials (median 58.247 tasks/s). Per-repetition logs and summary are in [`tests/results/20261219T-cfd9d21-reliability/`](../tests/results/20261219T-cfd9d21-reliability/); run measurements and limitations are in its `summary.json`.

### Outstanding verification and limitations

- GitHub Actions [run 45](https://github.com/ayushrr-69/ExecFabric/actions/runs/50528786426) verified pushed source/evidence commit `d021e829391ece64801752c33ce8e2fbad17bc27`: regular configure/build succeeded and CTest passed **30/30** (22.15 seconds for the process integration); ThreadSanitizer configure/build succeeded and CTest passed **30/30** (62.17 seconds for process integration), with no sanitizer diagnostics. Docker Compose recovery smoke, persistent gRPC benchmark smoke and the CLI benchmark matrix all passed.
- The final progress-log-only follow-up is pushed separately; its exact-SHA workflow run is linked in the milestone completion report. Local ThreadSanitizer execution remains blocked by the WSL2 runtime mapping error, while hosted Ubuntu TSan execution is verified.
- The benchmark is a local Compose deployment on one host. It includes RPCs, local scheduling, client polling, and container overhead. The executor is still single-coordinator/SQLite and does not provide coordinator failover, replicated storage, exactly-once execution, authenticated gRPC, or production availability.
- GitHub repository description/topics and license are suggestions only. The repository has no selected license; do not imply public reuse rights.
