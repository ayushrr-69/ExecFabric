# ADR 0008: private Compose deployment and CLI benchmark

## Status

Accepted for Milestone 5.

## Context

The project needs a reproducible local deployment and measurable end-to-end behavior without changing its single-coordinator SQLite design or adding infrastructure unrelated to the MVP.

## Decisions

- Build coordinator and worker images from Ubuntu 22.04 with CMake Release and C++20; use separate multistage Dockerfiles and non-root runtime users.
- Keep all Compose services on an internal network and publish no ports by default. The coordinator health check invokes the existing metrics RPC.
- Store the SQLite file on a named volume. Container removal retains data unless operators explicitly pass `--volumes`.
- Make worker capacity and lease duration environment-configurable. Keep exactly two named worker services in the sample deployment so worker ownership and crash injection are easy to inspect.
- Exercise startup, worker distribution, coordinator restart, and lease reassignment in an isolated uniquely named Compose project. The test removes only its own project and volume.
- Measure through the shipped CLI and gRPC API. Use a fixed handler workload, multiple configurations and repeated trials; print all trial data and summarize medians. Do not compare container runs as evidence of multi-host scale.

## Consequences

The Compose network is convenient for a trusted local demonstration, but transport remains insecure and the coordinator is still a single point of availability. Ubuntu release tags and package repositories provide a stable build family, not bit-for-bit reproducible images; exact base-image digests and apt package snapshots are not pinned. Benchmark numbers include CLI process startup, coordinator RPCs, and status polling overhead. This makes the run representative of the simple client interface but not a microbenchmark of the queue or executor alone.
