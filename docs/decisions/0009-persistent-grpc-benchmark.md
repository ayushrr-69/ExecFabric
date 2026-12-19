# ADR 0009: persistent gRPC benchmark client

## Status

Accepted for the portfolio verification milestone.

## Context

The first CLI benchmark started a CLI process and invoked `docker compose exec` for each submission and status query. That measures the useful end-to-end client path, but repeated process startup can dominate short tasks and confound worker-capacity comparisons.

## Decision

Keep the CLI benchmark as the end-to-end baseline. Add a separate C++ client that reuses one gRPC channel and stub per trial, submits a batch, then polls task state over that same channel. Run one client process inside the coordinator container for each trial. Capture per-task latency samples and emit raw JSON which the host runner stores as CSV alongside environment metadata.

## Consequences

The gRPC benchmark removes repeated CLI and Compose process starts while preserving task submission, queueing, execution, completion reporting, and status polling in the measurement. It still includes client RPC serialization, coordinator work, worker execution, and polling effects. It is not a queue-only microbenchmark. CLI baseline and persistent-client results are not directly interchangeable. Docker Desktop's mutable Ubuntu tag and apt repositories also mean the build is not bit-for-bit reproducible.
