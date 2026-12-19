# Operations and troubleshooting

## Start, inspect, and stop

Run `docker compose up --build --detach` to build the two images and start one coordinator plus workers A and B. No port is published to the host; the services communicate over the Compose internal network. Use `docker compose ps` for container health and `docker compose logs --follow coordinator worker-a worker-b` for lifecycle events. Run the CLI through the coordinator container as shown in the README.

`WORKER_CAPACITY` sets the capacity of each worker (default 2). `LEASE_DURATION_MS` configures coordinator task leases (default 10000 ms). Set them in the shell or a Compose `.env` file. Choose a lease long enough for heartbeat scheduling and expected pauses; a lease expiry can overlap an old handler with a retry.

Use `docker compose stop` for a graceful stop. Worker SIGTERM stops new acquisition, drains local accepted work, and attempts pending reports with a bounded per-report retry policy. The Compose grace period is 60 seconds; longer-running handlers or a large report backlog can be terminated when that deadline expires, after which eligible assignments are recovered by lease expiry. `docker compose restart coordinator` preserves the named database volume. `docker compose down` retains it; `docker compose down --volumes` deletes it.

The sample does not configure automatic container restart policies. After an unexpected worker exit, the surviving worker can process eligible retries; restore the stopped worker with `docker compose start worker-a` or `docker compose start worker-b`. Restart the coordinator explicitly with `docker compose restart coordinator`; its database volume remains mounted.

## Diagnose common issues

| Symptom | Checks and response |
| --- | --- |
| Coordinator is unhealthy | Inspect `docker compose logs coordinator`; verify the SQLite volume is writable and the configured address/lease arguments are valid. The health check makes a local `GetMetrics` RPC. |
| Worker is unhealthy or absent from metrics | Inspect its logs for registration and session errors. Confirm coordinator health and capacity is between 1 and 256. Worker process health only confirms process liveness. |
| Task remains `QUEUED` | Check workers are registered, have free slots, and include the task's handler. Inspect coordinator assignment logs and metrics. |
| Task returns to `QUEUED` with a higher attempt | A lease expired or the handler reported a retryable failure. Check worker/coordinator logs and compare handler duration, heartbeat cadence, and lease duration. |
| Task reaches `FAILED` | Read its CLI status error and attempt count. The configured attempt limit is finite (default 3); unsupported handler names consume attempts. |
| Worker exits nonzero after stop | A completion report was not acknowledged within its bounded shutdown window. Inspect its completion-delivery log; the coordinator can recover an eligible task after lease expiry. |
| Results disappear after cleanup | `docker compose down --volumes` intentionally removed the database volume. Container restart and `down` alone preserve it. |
| Compose smoke fails | The test prints service logs before cleanup. Re-run with Docker Compose v2 and sufficient time for image builds and the deliberate lease-expiry scenario. |

The coordinator's task-state counters and retry/expiry/restart counters are stored in SQLite. Registered worker sessions, capacity, and outstanding assignments are in-memory snapshots and reset on coordinator restart. Logs and metrics are diagnostic; SQLite remains authoritative for task state.
