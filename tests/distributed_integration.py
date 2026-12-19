import subprocess
import sys
import time


coordinator_exe, worker_exe, cli_exe = sys.argv[1:4]
address = "127.0.0.1:50127"
processes = []


def run_cli(*arguments):
    return subprocess.check_output([cli_exe, address, *arguments], text=True).strip()


try:
    coordinator = subprocess.Popen([coordinator_exe, address], stdout=subprocess.DEVNULL)
    processes.append(coordinator)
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
    worker_process.terminate()
    worker_process.wait(timeout=8)

    shutdown_deadline = time.monotonic() + 5
    while time.monotonic() < shutdown_deadline:
        shutdown_status = run_cli("status", shutdown_task)
        if "state=SUCCEEDED" in shutdown_status:
            break
        time.sleep(0.05)
    assert "state=SUCCEEDED" in shutdown_status, shutdown_status
finally:
    for process in reversed(processes):
        process.terminate()
    for process in reversed(processes):
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
