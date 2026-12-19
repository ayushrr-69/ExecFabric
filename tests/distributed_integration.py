import subprocess
import socket
import sys
import tempfile
import time


coordinator_exe, worker_exe, cli_exe = sys.argv[1:4]
address = "127.0.0.1:50127"
processes = []
database_dir = tempfile.TemporaryDirectory(prefix="execfabric-integration-")
database_path = database_dir.name + "/coordinator.db"


def run_cli(*arguments):
    return subprocess.check_output([cli_exe, address, *arguments], text=True).strip()


def wait_for_coordinator(timeout=5):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", 50127), timeout=0.2):
                return
        except OSError:
            time.sleep(0.05)
    raise AssertionError("coordinator did not start listening before deadline")


try:
    coordinator = subprocess.Popen([coordinator_exe, address, database_path, "2000"], stdout=subprocess.DEVNULL)
    processes.append(coordinator)
    wait_for_coordinator()
    time.sleep(0.5)
    workers = [
        subprocess.Popen([worker_exe, address, "worker-a", "1"], stdout=subprocess.DEVNULL),
        subprocess.Popen([worker_exe, address, "worker-b", "1"], stdout=subprocess.DEVNULL),
    ]
    processes.extend(workers)
    time.sleep(0.5)

    task_ids = [
        run_cli("submit", "echo", "1", f"payload-{index}")
        for index in range(8)
    ]
    deadline = time.monotonic() + 20
    completed = {}
    while time.monotonic() < deadline:
        completed.clear()
        for task_id in task_ids:
            status = run_cli("status", task_id)
            if "state=SUCCEEDED" in status:
                completed[task_id] = status
        if len(completed) == len(task_ids):
            break
        time.sleep(0.1)

    assert len(completed) == len(task_ids), f"tasks did not complete: {completed}"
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
    time.sleep(0.4)  # Let the worker accept the assignment and enter outage_echo.
    coordinator.kill()  # Abruptly remove the coordinator before the report can commit.
    coordinator.wait(timeout=5)
    time.sleep(2.0)  # Keep coordinator unavailable while outage_echo is running.
    coordinator = subprocess.Popen([coordinator_exe, address, database_path, "2000"], stdout=subprocess.DEVNULL)
    processes.append(coordinator)
    wait_for_coordinator()
    recovery_deadline = time.monotonic() + 12
    while time.monotonic() < recovery_deadline:
        outage_status = run_cli("status", report_outage_task)
        if "state=SUCCEEDED" in outage_status:
            break
        time.sleep(0.1)
    assert "state=SUCCEEDED" in outage_status, outage_status
    assert "attempt=2" in outage_status, outage_status
    assert "worker=" in outage_status and "result=" in outage_status, outage_status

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
    worker_process.kill()
    worker_process.wait(timeout=8)

    # Register a fresh process so lease recovery is verified independently of
    # the surviving worker's prior slot and acquisition sequence state.
    recovery_worker = subprocess.Popen(
        [worker_exe, address, "worker-recovery", "1"], stdout=subprocess.DEVNULL
    )
    processes.append(recovery_worker)

    shutdown_deadline = time.monotonic() + 12
    while time.monotonic() < shutdown_deadline:
        shutdown_status = run_cli("status", shutdown_task)
        if "state=SUCCEEDED" in shutdown_status:
            break
        time.sleep(0.05)
    assert "state=SUCCEEDED" in shutdown_status, shutdown_status

    # A coordinator process restart must retain terminal task outcomes and recover queued work.
    coordinator.terminate()
    coordinator.wait(timeout=5)
    coordinator = subprocess.Popen([coordinator_exe, address, database_path, "2000"], stdout=subprocess.DEVNULL)
    processes.append(coordinator)
    wait_for_coordinator()
    for task_id in task_ids + [report_outage_task, shutdown_task]:
        assert "state=SUCCEEDED" in run_cli("status", task_id), task_id
finally:
    for process in reversed(processes):
        process.terminate()
    for process in reversed(processes):
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
    database_dir.cleanup()

