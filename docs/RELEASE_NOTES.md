# Technical release notes

## Portfolio verification update

- Added a persistent gRPC benchmark client, raw per-trial samples, environment metadata, and reproducible throughput, latency, and speedup charts.
- Added repeated coordinator/worker crash experiments and recorded their observed recovery outcomes.
- Improved completion-report queue retirement and lease-sweep consistency, with regression coverage.
- Added Docker Compose deployment and fault-recovery documentation.

See [verification records](VERIFICATION.md) for the exact test runs, benchmark conditions, and known limitations.
