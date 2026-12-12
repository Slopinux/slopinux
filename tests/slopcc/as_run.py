"""Running many commands at once for the slopas tests, without threads (one process
polls its children, so nothing forks while another thread holds a lock)."""

import os
import subprocess
import time


def jobs_count():
    try:
        n = len(os.sched_getaffinity(0))
    except AttributeError:
        n = os.cpu_count() or 1
    return max(1, min(n, 16))


def run_all(cmds, timeout=120, jobs=None):
    """Runs every argument list in `cmds`; returns [(returncode, stdout, stderr)] in
    order. A command that runs longer than `timeout` seconds is killed and reported
    with return code None."""
    jobs = jobs or jobs_count()
    results = [None] * len(cmds)
    running = {}
    nxt = 0
    while nxt < len(cmds) or running:
        while nxt < len(cmds) and len(running) < jobs:
            p = subprocess.Popen(cmds[nxt], stdin=subprocess.DEVNULL,
                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            running[p] = (nxt, time.monotonic())
            nxt += 1
        done = False
        for p in list(running):
            i, start = running[p]
            if p.poll() is not None:
                out, err = p.communicate()
                results[i] = (p.returncode, out, err)
                del running[p]
                done = True
            elif time.monotonic() - start > timeout:
                p.kill()
                out, err = p.communicate()
                results[i] = (None, out, err)
                del running[p]
                done = True
        if not done:
            time.sleep(0.005)
    return results
