# Portfolio release notes

## Portfolio polish

- Fixed worker completion-report queue retirement so rejection or bounded delivery exhaustion affects only the matching report.
- Made lease-sweep selection, update, counters, capacity accounting, and logs share one cutoff; added deterministic regression coverage.
- Added a persistent gRPC benchmark client, raw per-trial results, reproducible SVG plots, and reliability repetition tooling.
- Added real Compose fault logs and concise project documentation.

## Suggested GitHub repository metadata

- **Description:** C++20 distributed task scheduler with gRPC workers, SQLite recovery, lease-based retries, and measured fault tests.
- **Topics:** `cpp`, `cpp20`, `grpc`, `distributed-systems`, `task-scheduler`, `sqlite`, `thread-pool`, `fault-tolerance`.
- **License:** No license is selected or added in this release. MIT is a reasonable permissive option for a personal portfolio, but adding a license grants rights to others and requires the owner's explicit choice.

Repository description, topics, visibility, and license settings are intentionally not changed by this project patch.
