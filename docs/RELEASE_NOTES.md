# Portfolio release notes

## Portfolio polish

- Fixed worker completion-report queue retirement so rejection or bounded delivery exhaustion affects only the matching report.
- Made lease-sweep selection, update, counters, capacity accounting, and logs share one cutoff; added deterministic regression coverage.
- Added a persistent gRPC benchmark client, raw per-trial results, reproducible SVG plots, and reliability repetition tooling.
- Added real Compose fault logs and concise project documentation.

## Evidence-based resume summary

Built ExecFabric, a C++20 task scheduler with a gRPC coordinator, independent workers, SQLite-backed task leases and bounded retries. Implemented priority/FIFO scheduling, a local thread pool, transactional claims, stale-attempt rejection and crash-recovery tests; verified 30/30 local CTest cases and ran repeated fault experiments plus a 180-trial single-host benchmark matrix. Benchmark outcomes are environment-specific and include no claim of exactly-once side effects or multi-machine scale.

## Suggested GitHub repository metadata

- **Description:** C++20 distributed task scheduler with gRPC workers, SQLite recovery, lease-based retries, and measured fault tests.
- **Topics:** `cpp`, `cpp20`, `grpc`, `distributed-systems`, `task-scheduler`, `sqlite`, `thread-pool`, `fault-tolerance`.
- **License:** No license is selected or added in this release. MIT is a reasonable permissive option for a personal portfolio, but adding a license grants rights to others and requires the owner's explicit choice.

Repository description, topics, visibility, and license settings are intentionally not changed by this project patch.
