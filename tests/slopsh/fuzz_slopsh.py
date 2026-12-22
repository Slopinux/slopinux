"""Deterministic, time-bounded lexer/parser corpus for the UBSan slopsh build."""

from collections import Counter
import os
from pathlib import Path
import random
import re
import resource
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
SHELL = BUILD / "bin" / "slopsh-ubsan"
SEED = 0x5A10
GROUP_SIZE = 4096
PER_INPUT_SECONDS = 2
# The limit of the whole run, in seconds. The slopcc build's target passes a longer one:
# its code is not optimised (Stage 8 #14k, D-150).
TOTAL_SECONDS = os.environ.get("SLOPSH_FUZZ_TOTAL_LIMIT") or "90"
if not re.fullmatch(r"[1-9][0-9]*", TOTAL_SECONDS):
    print(f"slopsh-fuzz: SLOPSH_FUZZ_TOTAL_LIMIT={TOTAL_SECONDS!r}: expected a positive integer",
          file=sys.stderr)
    sys.exit(2)
TOTAL_SECONDS = int(TOTAL_SECONDS)

BYTES = b"aB09_ \t\n$?{}#'\"`\\<>|()&;=*-/:[]\x01\x1b\x7f\x80\xff"
TOKENS = (
    b"if", b"then", b"else", b"fi", b"for", b"in", b"do", b"done",
    b"case", b"esac", b"!", b"x=1", b":", b"word", b"|", b"&&", b"||",
    b"&", b";", b";;", b"\n", b"(", b")", b"{", b"}", b"2>&1",
    b"<<EOF", b"<<-'EOF'", b"EOF", b"<", b">", b">|", b"# comment\n",
    b"\\\n", b"'quoted ;'", b'"$@"', b'"unterminated', b"${x:-y}",
    b"${x%%.*}", b"$((x += 2))", b"$((1 + $( : )))", b"$( : )", b"$(",
)

TEMPLATES = (
    b"if :; then : '%d'; elif ! :; then :; else :; fi\n",
    b"f() { for x in %d 'a b'; do : \"$x\"; done; }; f\n",
    b"case %d in a|b) :;; *) : ${x%%.*};; esac\n",
    b"( : %d | : 3>target ) && { :; } || : &\n",
    b": <<-EOF 3<<'RAW'\n\t${x:-$( : %d )}\n\tEOF\n$raw\nRAW\n",
    b'x=$((%d + (7 << 2))); : "${x:-${y:+$((2 * 3))}}"\\\n suffix\n',
    b"while : %d; do until :; do break; done; done\n",
    b": $(case %d in *) :;; esac) <<EOF\n$( : )\nEOF\n",
)


def corpus():
    rng = random.Random(SEED)
    for _ in range(GROUP_SIZE):
        sample = bytes(rng.choices(BYTES, k=rng.randrange(24, 257)))
        yield "bytes", b": " + sample, None
    for _ in range(GROUP_SIZE):
        sample = b" ".join(rng.choices(TOKENS, k=rng.randrange(8, 41)))
        yield "tokens", sample, None
    for index in range(GROUP_SIZE):
        sample = rng.choice(TEMPLATES).replace(b"%d", str(index).encode(), 1)
        if index % 4 == 0:
            yield "valid grammar", sample, 0
        elif index % 4 == 1:
            yield "incomplete grammar", sample + b"if :; then\n", 2
        elif index % 4 == 2:
            cut = rng.randrange(1, len(sample))
            yield "truncated grammar", sample[:cut], None
        else:
            point = rng.randrange(len(sample))
            yield "mutated grammar", sample[:point] + rng.choice(TOKENS) + sample[point + 1:], None


def check_instrumentation():
    # Checking just the executable could count traps from sloplibc and miss
    # an accidentally uninstrumented lexer or parser.
    for name in ("word", "parse"):
        obj = BUILD / "obj" / "ubsan" / "slopsh" / f"{name}.o"
        result = subprocess.run(["objdump", "-d", obj], check=True, capture_output=True,
                                timeout=PER_INPUT_SECONDS)
        if re.search(rb"\bud2\b", result.stdout) is None:
            raise RuntimeError(f"no trap instructions in {obj}")


def run_input(cwd, source, expected, deadline):
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise RuntimeError("suite deadline exceeded")
    try:
        # Feed the production noninteractive, syntax-only entry point. No
        # expansion, redirections or command execution is needed by this test.
        result = subprocess.run([SHELL, "-n"], input=source, cwd=cwd,
                                env={"PATH": ""}, capture_output=True,
                                timeout=min(PER_INPUT_SECONDS, remaining))
    except subprocess.TimeoutExpired as error:
        raise RuntimeError(f"timed out after {error.timeout:.3f}s") from error
    statuses = (0, 2) if expected is None else (expected,)
    if (result.returncode not in statuses or result.stdout or
            bool(result.stderr) != (result.returncode == 2)):
        raise RuntimeError(
            f"status={result.returncode}, expected {statuses}; "
            f"stdout={result.stdout!r}; stderr={result.stderr!r}"
        )
    return result.returncode


def exercise(report, cwd):
    started = time.monotonic()
    deadline = started + TOTAL_SECONDS
    check_instrumentation()
    # A regression in -n must fail before running any of the generated cases.
    run_input(cwd, b": >must-not-execute\nexit 91\n", 0, deadline)
    if any(cwd.iterdir()):
        raise RuntimeError("syntax-only preflight created a file")
    for source, status in (
        (b": \x00\n", 2),
        (b": " + b"x" * 16382, 0),
        (b": " + b"x" * 16383, 2),
        (b": " + b" x" * 255, 0),
        (b": " + b" x" * 256, 2),
    ):
        run_input(cwd, source, status, deadline)

    counts = Counter()
    seen = set()
    for index, (kind, source, expected) in enumerate(corpus(), 1):
        try:
            status = run_input(cwd, source, expected, deadline)
        except RuntimeError as error:
            raise RuntimeError(f"case {index} ({kind}): {error}\ninput: {source!r}") from error
        counts[kind, status] += 1
        seen.add(source)
    if len(seen) < 10_000:
        raise RuntimeError(f"only {len(seen)} distinct generated inputs")
    if any(cwd.iterdir()):
        raise RuntimeError("syntax-only run created a file")
    for (kind, status), count in sorted(counts.items()):
        print(f"{kind}, status {status}: {count}", file=report)
    print(f"generated inputs: {sum(counts.values())} ({len(seen)} distinct)", file=report)
    print(f"elapsed: {time.monotonic() - started:.2f}s", file=report)
    return sum(counts.values())


def main():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    work = BUILD / "test"
    work.mkdir(parents=True, exist_ok=True)
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    report_path = reports / f"slopsh-fuzz-{stamp}-{os.getpid()}.txt"
    with report_path.open("w") as report, tempfile.TemporaryDirectory(
            prefix="slopsh-fuzz-", dir=work) as directory:
        print(f"binary: {SHELL}\nseed: {SEED:#x}\ntimeout: {PER_INPUT_SECONDS}s per input, "
              f"{TOTAL_SECONDS}s overall", file=report)
        try:
            count = exercise(report, Path(directory))
        except (RuntimeError, OSError, subprocess.SubprocessError) as error:
            print(f"FAIL: {error}", file=report)
            print(f"slopsh-fuzz: FAIL; report: {report_path}")
            print(error)
            return 1
        print("PASS", file=report)
    print(f"slopsh-fuzz: PASS ({count} inputs); report: {report_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
