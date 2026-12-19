# Recording a real fault demonstration

The Compose smoke test executes real coordinator and worker processes. It reports worker ownership, persisted results after coordinator restart, task attempt after a worker kill, metrics, and the structured process logs captured from Docker. It never substitutes generated output for observations.

From a Linux shell or WSL distribution integrated with Docker Desktop:

```sh
mkdir -p assets/demos
script -q -c 'python3 tests/docker_compose_smoke.py' assets/demos/compose-terminal.typescript
```

`script` records the terminal session while the smoke test creates and removes its own uniquely named Compose project and volume. Do not run `docker compose down --volumes` against the default project as part of this demo. The default SQLite volume is not used by the isolated smoke test.

If terminal recording is unavailable, run the test directly and save its real output:

```sh
python3 tests/docker_compose_smoke.py 2>&1 | tee assets/demos/compose-fault-demo.log
```

The checked-in `.log` file, when present, must be captured from a successful execution and include the actual commit, task results, metrics, and emitted lifecycle events. It is evidence for that run only, not a guarantee about future environments.
