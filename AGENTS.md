# ExecFabric contributor instructions

## Scope and approval

- Work on the approved milestone only. Finish and summarize that work, then wait for explicit approval before starting the next milestone.
- Before implementing, explain the problem, the fundamentals needed to understand it, the minimum tools, and the proposed design. Prefer a small runnable component with a clear execution path.
- Keep the project buildable and add appropriate tests alongside implementation. Prefer Linux or WSL2 and document the exact commands used.

## Engineering conventions

- Use C++20, RAII, explicit ownership, and documented thread-safety boundaries. Keep handlers separate from queue synchronization and coordinator state changes.
- Implement the core thread pool, scheduling policy, dependency algorithms, and recovery logic in this repository. Use libraries for transport, persistence, testing, and benchmarking.
- Keep the MVP single-coordinator with registered task handlers. Describe duplicate execution and recovery limits accurately. Claims about performance require measured results, and local multiprocess measurements describe only the tested host and workload.
- Keep dependencies and changes scoped to the milestone. Document significant architectural decisions under `docs/decisions/`.

## Milestone handoff

1. Create or update `docs/PROGRESS.md` after each implementation milestone with completed work, modified files, test commands and results, known issues, and next steps.
2. Update `docs/ARCHITECTURE.md` when the architecture changes and extend `docs/LEARNING_GUIDE.md` with the concepts behind the implementation.
3. Record measured benchmark results with the commit, commands, workload, environment, and limitations.
4. Make meaningful Git commits for completed components.
5. Summarize implementation, execution flow, complexity, trade-offs, limitations, verification, and interview questions. Wait for approval before advancing.
