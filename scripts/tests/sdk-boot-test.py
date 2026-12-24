#!/usr/bin/env python3
"""Boot-test components in QEMU from their own directory and the SDK (D-240).

BUILD/test/sdk-boot/ gets repositories as sdk-test.py makes them: a component's directory, the
unpacked archive and a Makefile. slopfetch must pass its boot test in the SDK's test image and
slophello must boot as PID 1. The other boots must fail, each for its own reason: a script
that prints the success line in several ways and exits 1, one that is killed, one that hangs, a
test image without a script, and a PID 1 that prints the expected text in a longer line.
A program slopinit must run as /init: with this build's slopinit a boot test passes, with
slophello in its place it fails.

Environment: that of sdk-test.py, and KERNEL, TIMEOUT and optionally QEMU_ACCEL.
"""
from concurrent.futures import ThreadPoolExecutor
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

spec = importlib.util.spec_from_file_location("sdk_test", Path(__file__).with_name("sdk-test.py"))
sdk_test = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sdk_test)

WORK = sdk_test.BUILD / "test" / "sdk-boot"
PASS = "[result] boot-test: PASS"
SCRIPTS = {
    "imitates": f"""echo "boot-test: PASS"
echo "{PASS}"
printf 'x\\r{PASS}\\r\\n'
printf '\\n{PASS}' >&2
exit 1
""",
    "killed": "kill -9 $$\n",
    "hangs": "echo hanging\nsleep 1000\n",
}
SLOPFETCH = "$(eval $(call BOOT_TEST,slopfetch,tests/slopfetch/boot.sl,slopfetch))\n" + "".join(
    f"$(eval $(call BOOT_TEST,{name},{name}.sl,slopfetch))\n" for name in (*SCRIPTS, "absent")) + """
define BASE_ONLY
boot-test-base-only: $(BUILD)/.audit-slopfetch
	@mkdir -p $(BUILD)/boot
$(call BOOT,base-only,[result] boot-test: PASS,$(SDK)/image/base.cpio)
endef
$(eval $(BASE_ONLY))
"""
SLOPINIT = """$(eval $(call BOOT_TEST,slopinit,true.sl,slopinit))
$(BUILD)/.audit-slopinit:
	@mkdir -p $(BIN)
	@cp %s $(BIN)/slopinit
	@touch $@
"""
SLOPHELLO = "$(eval $(call BOOT_INIT,slophello,%s))\n"
# Repository, test, more arguments for make, whether it passes, a whole line of the serial log
# and a part of what make prints.
BOOTS = [
    ("slopfetch", "hangs", ["TIMEOUT=30"], False, "[test] hanging", "did not exit within 30s"),
    ("slopfetch", "slopfetch", [], True, PASS, "boot-test-slopfetch: PASS"),
    ("slopfetch", "imitates", [], False, "[result] boot-test: FAIL (exit status 1)", "FAIL"),
    ("slopfetch", "killed", [], False, "[result] boot-test: FAIL (killed by signal 9)", "FAIL"),
    ("slopfetch", "base-only", [], False, "[test] slopsh: /test: No such file or directory", "FAIL"),
    ("slophello", "slophello", [], True, "Slopinux slophello: boot ok", "PASS"),
    ("slophello-part", "slophello", [], False, "Slopinux slophello: boot ok", "FAIL"),
    ("slopinit", "slopinit", [], True, PASS, "boot-test-slopinit: PASS"),
    ("slopinit-other", "slopinit", [], False, "Slopinux slophello: boot ok", "FAIL"),
]


def make(repository, *args):
    settings = [f"{n}={os.environ[n]}" for n in ("KERNEL", "TIMEOUT", "QEMU_ACCEL")
                if os.environ.get(n)]
    # Both components are C, so neither the build nor the SDK's spam may need Rust.
    return sdk_test.make(WORK / repository, "RUSTC=/no/rustc", *settings, *args)


def boot(repository, test, args, passes, line, message):
    """(name, the problems found, the qemu-timing line)"""
    status, output = make(repository, f"boot-test-{test}", *args)
    name = f"{repository}: boot-test-{test}"
    timing = "".join(re.findall(r"^qemu-timing: .*$", output, re.M))
    found = re.search(r"(log|report): (\S+)$", output, re.M)
    log = found and Path(found[2])
    if log and found[1] == "report":
        log = Path(re.search(r"^log: (.*)$", log.read_text(), re.M)[1])
    if not log:
        return name, [f"no boot: {output}"], timing
    console = log.read_text(errors="replace")
    problems = []
    if (status == 0) != passes:
        problems.append("passed" if status == 0 else "failed")
    if line not in (text.rstrip("\r") for text in console.split("\n")):
        problems.append(f"no line '{line}' on the console")
    if message not in output:
        problems.append(f"make does not say '{message}'")
    return name, problems and [*problems, output, console], timing


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    sdk_test.repository(WORK / "slopfetch", ["slopfetch"], SLOPFETCH)
    shutil.copytree(sdk_test.ROOT / "tests/slopfetch", WORK / "slopfetch/tests/slopfetch")
    for name, text in SCRIPTS.items():
        (WORK / "slopfetch" / f"{name}.sl").write_text(text)
    sdk_test.repository(WORK / "slophello", ["slophello"],
                        SLOPHELLO % "Slopinux slophello: boot ok")
    sdk_test.repository(WORK / "slophello-part", ["slophello"], SLOPHELLO % "slophello: boot ok")
    for name, program in (("slopinit", sdk_test.BUILD / "bin/slopinit"),
                          ("slopinit-other", WORK / "slophello/build/bin/slophello")):
        sdk_test.repository(WORK / name, ["slophello"], SLOPINIT % program)
        (WORK / name / "true.sl").write_text("exit 0\n")
    lines = []
    failed = False

    def report(name, problems, timing=""):
        nonlocal failed
        failed = failed or bool(problems)
        lines.extend(filter(None, [timing, *(f"FAIL: {name}: {p.rstrip()}" for p in problems)]))
        lines.append(f"{name}: {'NOT as expected' if problems else 'as expected'}")

    # Build before the boots, which then only read what they share.
    for name in ("slopfetch", "slophello", "slophello-part"):
        status, output = make(name, f"{WORK / name}/build/.audit-{name.removesuffix('-part')}")
        if status != 0:
            report(name, [output])
    spam = subprocess.run([WORK / "slopfetch/sdk/bin/spam", "--help"], text=True,
                          capture_output=True)
    report("the SDK's spam on this host",
           [] if spam.returncode == 0 and "spam" in spam.stdout else [spam.stdout + spam.stderr])
    status, output = make("slopfetch", "boot-test-absent")
    report("a script file that does not exist",
           [] if status != 0 and "No rule to make target 'absent.sl'" in output else [output])
    if not failed:
        with ThreadPoolExecutor(3) as pool:
            for result in pool.map(lambda args: boot(*args), BOOTS):
                report(*result)
    lines.append(f"sdk-boot-test: {'FAIL' if failed else 'PASS'} ({len(BOOTS)} boots)")
    text = "\n".join(lines)
    print(text)
    reports = sdk_test.BUILD / "reports"
    reports.mkdir(exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    (reports / f"sdk-boot-{stamp}-{os.getpid()}.txt").write_text(text + "\n")
    return failed


if __name__ == "__main__":
    sys.exit(main())
