# Decision 0007: MVP observability and deterministic fault verification

## Status

Accepted for Milestone 4.

## Context

The durable coordinator already persists task state, completion receipts, attempts, and leases. Review and demonstration need a concise way to inspect system behavior, while tests need to inject failures and avoid guessing event order with arbitrary sleeps.

## Decision

- Add a read-only `GetMetrics` RPC. Derive task states, attempts/retries, and accepted receipt counts from SQLite; persist lease-expiration and coordinator-restart recovery counters in SQLite transactions. Report registered workers, summed capacity slots, and outstanding assignments as explicitly volatile snapshots.
- Emit flushed key/value lifecycle events to stderr without task payloads.
- Inject the coordinator's wall-clock source so unit tests can advance lease time deterministically. Keep the production default tied to the system clock.
- Drive process fault tests with bounded polling on RPC state and flushed worker logs. Keep end-to-end timeouts bounded and treat them as failure bounds, not claimed recovery performance.
- Use the existing multi-process CTest integration as the reproducible demo instead of adding another process orchestration dependency or an independent duplicate script.

## Consequences

Operators can inspect current task outcomes and demonstrate retries/recovery with the existing CLI. Worker counts reset with coordinator sessions, while task and recovery counters survive coordinator restart. Metrics are point-in-time snapshots, not a monitoring backend. Single-host process tests establish only the tested local failure behavior. At-least-once execution and duplicate external side effects remain possible.

