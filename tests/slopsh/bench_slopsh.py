"""Reproducible Slopsh startup, execution, script, pipeline and RSS workloads."""

import os
from pathlib import Path
import selectors
import statistics
import subprocess
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
SHELL = BUILD / "bin" / "slopsh"
ENV = {"PATH": str(BUILD / "bin")}
SAMPLES = 60


def median_ms(args):
    results = []
    for iteration in range(SAMPLES + 5):
        start = time.perf_counter_ns()
        subprocess.run([SHELL, *args], env=ENV, stdin=subprocess.DEVNULL,
                       stdout=subprocess.DEVNULL, check=True)
        if iteration >= 5:
            results.append(time.perf_counter_ns() - start)
    return statistics.median(results) / 1e6


def resident_kib():
    with subprocess.Popen([SHELL], env=ENV, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE) as child:
        try:
            child.stdin.write(b"v='two words'; slopbox printf '%s\\n' \"$v\"\n")
            child.stdin.flush()
            with selectors.DefaultSelector() as selector:
                selector.register(child.stdout, selectors.EVENT_READ)
                if (not selector.select(timeout=5)
                        or os.read(child.stdout.fileno(), 4096) != b"two words\n"):
                    raise RuntimeError("RSS workload did not complete")
            usage = Path(f"/proc/{child.pid}/smaps_rollup").read_text()
            return next(int(line.split()[1]) for line in usage.splitlines()
                        if line.startswith("Rss:"))
        finally:
            child.stdin.close()
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
                raise


def main():
    work = BUILD / "test"
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="slopsh-bench-", dir=work) as directory:
        script = Path(directory) / "assignments.sl"
        script.write_text("value='two words'; : \"$value\"\n" * 1000)
        source = Path(directory) / "data"
        source.write_bytes(b"0123456789abcdef\n" * 250000)
        pipeline = 'slopbox cat <"$1" | slopbox wc'
        results = (
            "Slopsh benchmark (host; warm median, 60 samples per timing)\n"
            f"ELF size: {SHELL.stat().st_size} bytes\n"
            f"startup (-c ':'): {median_ms(['-c', ':']):.3f} ms\n"
            f"one Slopbox command: {median_ms(['-c', 'slopbox echo ok']):.3f} ms\n"
            f"1,000 assignment/no-op lines: {median_ms([script]):.3f} ms\n"
            f"4.25 MB cat | wc: {median_ms(['-c', pipeline, 'bench', source]):.3f} ms\n"
            f"shell RSS after one assignment and external command: {resident_kib()} KiB\n"
        )
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    report = reports / f"slopsh-bench-{stamp}-{os.getpid()}.txt"
    report.write_text(results)
    print(results, end="")
    print(f"report: {report}")


if __name__ == "__main__":
    main()
