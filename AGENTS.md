# Contributor instructions

- Keep changes focused, buildable, and consistent with the documented single-coordinator architecture.
- Use C++20, RAII, explicit ownership, and clear synchronization boundaries. Document thread-safety requirements in public interfaces.
- Never run handlers or outbound RPCs while holding queue locks, coordinator locks, or SQLite transactions.
- Add deterministic tests for changed behavior. Keep correctness tests separate from benchmarks and report only measurements that were actually collected.
- Preserve the documented at-least-once execution semantics. Do not claim exactly-once side effects, coordinator failover, or multi-machine scalability without implementing and verifying them.
- Use registered task handlers; do not add arbitrary executable payloads or unrelated infrastructure.
- Keep credentials, environment files, local databases, build output, and temporary artifacts out of Git and Docker build contexts. Do not log task payloads or secrets.
- Do not change repository visibility, select a license, publish a release, rewrite Git history, or force-push without the owner's explicit approval.
- Update architecture and verification documentation when implementation or measured guarantees change.
