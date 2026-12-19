import subprocess
import socket
import sys
import tempfile
import time
from pathlib import Path


coordinator_exe, worker_exe, cli_exe = sys.argv[1:4]
address = "127.0.0.1:50127"
processes = []
log_handles = []
database_dir = tempfile.TemporaryDirectory(prefix="execfabric-integration-")
database_path = database_dir.name + "/coordinator.db"
coordinator_log_path = Path(database_dir.name) / "coordinator.log"
worker_logs = {}


def run_cli(*arguments):
    return subprocess.check_output([cli_exe, address, *arguments], text=True).strip()


def metrics():
    return {key: int(value) for key, value in
            (field.split("=", 1) for field in run_cli("metrics").split())}


def assert_capacity_bounds(snapshot):
    assert snapshot["assigned"] <= snapshot["capacity_slots"], snapshot
    assert snapshot["outstanding"] <= snapshot["capacity_slots"], snapshot


def wait_for_coordinator(timeout=5):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", 50127), timeout=0.2):
                run_cli("metrics")
                return
        except OSError:
            time.sleep(0.05)
        except subprocess.CalledProcessError:
            time.sleep(0.05)
    raise AssertionError("coordinator did not start listening before deadline")


def wait_until(description, predicate, timeout=15):
    deadline = time.monotonic() + timeout
    last_value = None
    while time.monotonic() < deadline:
        last_value = predicate()
        if last_value:
            return last_value
        time.sleep(0.05)
    raise AssertionError(f"timed out waiting for {description}; last observed={last_value!r}")


def wait_for_task_event(path, event, task_id, attempt, timeout=10):
    token = f"event={event} "
    def has_task_event():
        try:
            lines = Path(path).read_text(encoding="utf-8").splitlines()
            return any(token in line and f"task_id={task_id} " in line and
                       f"attempt={attempt}" in line for line in lines)
        except FileNotFoundError:
            return False
    return wait_until(f"{event} for task {task_id} attempt {attempt}", has_task_event, timeout)


def start_coordinator():
    handle = open(coordinator_log_path, "a", encoding="utf-8", buffering=1)
    log_handles.append(handle)
    process = subprocess.Popen([coordinator_exe, address, database_path, "2000"],
                               stdout=handle, stderr=subprocess.STDOUT)
    processes.append(process)
    wait_for_coordinator()
    return process


def start_worker(worker_id):
    log_path = Path(database_dir.name) / f"{worker_id}.log"
    handle = open(log_path, "a", encoding="utf-8", buffering=1)
    log_handles.append(handle)
    worker_logs[worker_id] = log_path
    process = subprocess.Popen([worker_exe, address, worker_id, "1"],
                               stdout=handle, stderr=subprocess.STDOUT)
    processes.append(process)
    return process


def task_status(task_id):
    return run_cli("status", str(task_id))


def task_attempt(status):
    return int(next(field.split("=", 1)[1] for field in status.split() if field.startswith("attempt=")))


def wait_for_state(task_id, state, timeout=15):
    def matching_status():
        status = task_status(task_id)
        return status if state in status else ""
    return wait_until(f"task {task_id} state={state}", matching_status, timeout)


try:
    coordinator = start_coordinator()

    # Queue a priority/FIFO batch before workers register, so claim order is observable.
    low_priority = run_cli("submit", "echo", "0", "priority-low")
    high_priority_first = run_cli("submit", "echo", "9", "priority-high-first")
    high_priority_second = run_cli("submit", "echo", "9", "priority-high-second")
    priority_ids = [int(low_priority), int(high_priority_first), int(high_priority_second)]

    workers = [start_worker("worker-a"), start_worker("worker-b")]
    wait_until("both workers registering", lambda: metrics()["workers"] >= 2)
    assert_capacity_bounds(metrics())
    for task_id in priority_ids:
        wait_for_state(task_id, "SUCCEEDED")
    assignment_order = []
    for line in coordinator_log_path.read_text(encoding="utf-8").splitlines():
        if "event=task_assigned" in line:
            fields = dict(field.split("=", 1) for field in line.split() if "=" in field)
            assignment_order.append(int(fields["task_id"]))
    assert assignment_order[:3] == [int(high_priority_first), int(high_priority_second), int(low_priority)], assignment_order

    # Hold each capacity-one worker on one long task so the two-worker assertion
    # checks concurrent ownership rather than which process wins a short-task race.
    task_ids = [run_cli("submit", "slow_echo", "1", f"payload-{index}") for index in range(2)]
    accepted = {}
    for task_id in task_ids:
        assigned = wait_for_state(task_id, "ASSIGNED", 10)
        owner = assigned.split("worker=")[1].split()[0]
        assert owner in worker_logs, (task_id, assigned)
        wait_for_task_event(worker_logs[owner], "task_accepted", task_id, 1, 10)
        accepted[task_id] = owner
    assert set(accepted.values()) == {"worker-a", "worker-b"}, accepted
    completed = {task_id: wait_for_state(task_id, "SUCCEEDED", 20) for task_id in task_ids}
    assert_capacity_bounds(metrics())
    assigned_workers = {status.split("worker=")[1].split()[0] for status in completed.values()}
    assert assigned_workers == {"worker-a", "worker-b"}, assigned_workers
    for task_id, status in completed.items():
        assert f"result=" in status and "payload-" in status, (task_id, status)

    # The handler finishes while reporting is unavailable. Restart must recover
    # its uncommitted assignment and allow another attempt to commit the result.
    report_outage_task = run_cli("submit", "outage_echo", "1", "report-outage")
    outage_deadline = time.monotonic() + 5
    while time.monotonic() < outage_deadline:
        outage_status = run_cli("status", report_outage_task)
        if "state=ASSIGNED" in outage_status:
            break
        time.sleep(0.05)
    assert "state=ASSIGNED" in outage_status, outage_status
    outage_worker = outage_status.split("worker=")[1].split()[0]
    wait_for_task_event(worker_logs[outage_worker], "task_accepted", report_outage_task, 1, 5)
    coordinator_crash_started = time.monotonic()
    coordinator.kill()  # Abruptly remove the coordinator before the report can commit.
    coordinator.wait(timeout=5)
    wait_for_task_event(worker_logs[outage_worker], "task_finished", report_outage_task, 1, 8)
    coordinator = start_coordinator()
    wait_for_coordinator()
    recovery_deadline = time.monotonic() + 12
    while time.monotonic() < recovery_deadline:
        outage_status = run_cli("status", report_outage_task)
        if "state=SUCCEEDED" in outage_status:
            break
        time.sleep(0.1)
    assert "state=SUCCEEDED" in outage_status, outage_status
    assert task_attempt(outage_status) >= 2, outage_status
    assert "worker=" in outage_status and "result=" in outage_status, outage_status
    coordinator_recovery_seconds = time.monotonic() - coordinator_crash_started
    outage_metrics = metrics()
    assert outage_metrics["restart_recoveries"] >= 1
    assert_capacity_bounds(outage_metrics)

    shutdown_task = run_cli("submit", "slow_echo", "1", "shutdown-drain")
    shutdown_deadline = time.monotonic() + 5
    assigned_status = ""
    while time.monotonic() < shutdown_deadline:
        assigned_status = run_cli("status", shutdown_task)
        if "state=ASSIGNED" in assigned_status:
            break
        time.sleep(0.05)
    assert "state=ASSIGNED" in assigned_status, assigned_status
    assigned_worker = assigned_status.split("worker=")[1].split()[0]
    worker_process = next(
        process for process in workers
        if process.args[2] == assigned_worker
    )
    wait_for_task_event(worker_logs[assigned_worker], "task_accepted", shutdown_task, 1, 5)
    worker_crash_started = time.monotonic()
    worker_process.kill()
    worker_process.wait(timeout=8)

    # Register a fresh process so lease recovery is verified independently of
    # the surviving worker's prior slot and acquisition sequence state.
    recovery_worker = start_worker("worker-recovery")

    shutdown_status = wait_for_state(shutdown_task, "SUCCEEDED", 12)
    assert "state=SUCCEEDED" in shutdown_status, shutdown_status
    assert task_attempt(shutdown_status) >= 2, shutdown_status
    worker_recovery_seconds = time.monotonic() - worker_crash_started

    failed_task = run_cli("submit", "missing_handler", "5", "expected-failure", "2")
    failed_status = wait_for_state(int(failed_task), "state=FAILED", 12)
    assert "attempt=2" in failed_status, failed_status
    before_restart_metrics = metrics()
    assert_capacity_bounds(before_restart_metrics)
    assert before_restart_metrics["lease_expirations"] >= 1, before_restart_metrics
    assert before_restart_metrics["retries"] >= 2, before_restart_metrics
    assert before_restart_metrics["failed"] == 1, before_restart_metrics

    # A coordinator process restart must retain all durable terminal outcomes.
    coordinator.terminate()
    coordinator.wait(timeout=5)
    coordinator = start_coordinator()
    for task_id in task_ids + priority_ids + [report_outage_task, shutdown_task]:
        assert "state=SUCCEEDED" in task_status(task_id), task_id
    assert "state=FAILED" in run_cli("status", str(failed_task))
    final_metrics = metrics()
    assert_capacity_bounds(final_metrics)
    assert final_metrics["succeeded"] == len(task_ids) + len(priority_ids) + 2, final_metrics
    assert final_metrics["failed"] == 1, final_metrics
    print("Priority FIFO tasks:", high_priority_first, high_priority_second, low_priority)
    print("Coordinator-recovered task:", task_status(report_outage_task))
    print("Worker-crash recovered task:", task_status(shutdown_task))
    print(f"worker_crash_to_success_seconds={worker_recovery_seconds:.6f}")
    print(f"coordinator_crash_to_success_seconds={coordinator_recovery_seconds:.6f}")
    print("Attempt-exhausted task:", task_status(failed_task))
    print("Fault demonstration complete:", run_cli("metrics"))
finally:
    for process in reversed(processes):
        process.terminate()
    for process in reversed(processes):
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
    for handle in log_handles:
        handle.close()
    database_dir.cleanup()
