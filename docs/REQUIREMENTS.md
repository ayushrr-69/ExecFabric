# Requirements

## Problem and use cases

ExecFabric schedules independent batch jobs across available worker processes. It tracks each submitted task and retries eligible unfinished work after a worker failure. Examples include image thumbnail generation, compressing independent files, and running parameter sweeps. The first demo will use a deterministic CPU workload with a small result.

## MVP functional requirements

| Area | Requirement |
| --- | --- |
| Submission | A CLI submits a registered handler type, bounded payload, and priority. A successful response returns a durable task ID. |
| Status | The CLI can query state, attempt count, and a small terminal result or error by ID. |
| Local executor | A synchronized priority queue feeds a fixed-size thread pool. Equal-priority tasks leave the ready queue in enqueue order. Handler exceptions become task failures. |
| Worker processes | Independent workers register capacity, heartbeat, and pull work when they have a free slot. Workers report outcomes over gRPC. |
| Recovery | Leases expire and retryable failures consume a finite attempt budget. Expired or superseded attempts cannot update task state. |
| Persistence | A coordinator restart with the same disk preserves accepted submissions and terminal results and recovers eligible outstanding tasks. |
| Observability | Expose task outcomes, attempts/retries, accepted completions, lease expirations, restart recoveries, and registered workers through a metrics RPC and emit actionable structured lifecycle logs without task payloads. |
| Deployment | Provide a private Compose deployment with one coordinator, two independent workers, configurable leases/capacity, and a persistent named SQLite volume. Do not publish insecure gRPC ports by default. |
| Portfolio verification | Run regular and ThreadSanitizer suites in Linux CI, exercise Compose restart/failure paths, and publish actual repeated CLI benchmark observations with their environment and limitations. |

## Quality and operating constraints

- Prefer a reproducible Linux or WSL2 build. Verify behavior using automated tests, a multiprocess fault demo, and measured performance baselines as they become available.
- Keep the scheduler, executor, transport, and persistence boundaries clear. Run user handlers outside coordinator and queue locks.
- Use registered, repeat-safe handlers and small inline payloads. Retried attempts may overlap with an earlier worker and repeat handler effects.
- The coordinator is a single point of failure. Scheduling and status depend on its availability and access to the database. Recovery after a process restart assumes intact local storage.
- The MVP serves a trusted local environment. Authentication and transport security are required before exposing the service beyond that environment.
- The fault demonstration must use bounded state/log polling and report the actual scenario outcome; a timeout is a test bound, not a recovery-time performance claim.
- Benchmarks are separate from correctness tests. Single-host containers do not demonstrate multi-machine scaling, and measurements include their stated CLI/RPC/polling overhead.

## Scope beyond the MVP

Portfolio polish covers Linux CI, Docker Compose, reproducible benchmarks, and a documented demo. Choose further extensions independently: backpressure, graceful draining, idempotent submission, retry backoff with jitter, dead-letter inspection and redrive, DAG dependencies, resource-aware placement, priority aging, and scheduling baselines. OpenCV, Zstandard, and a monitoring dashboard are optional.

MVP non-goals include coordinator failover, multi-tenancy, arbitrary executable payloads, preemption, cancellation, production internet exposure, and exactly-once execution.
