#!/usr/bin/env python3
"""Boot-test components in QEMU from their own directory and the SDK (D-240).

`make run-tests` must pass in the future repository of each component that has a boot test
tests/NAME/boot.sl, and must run that in the SDK's test image; component-repository-test.py writes these
repositories (D-246, D-249). sloplibc has no such script: its libc-test must pass there
as PID 1 (D-260). The other repositories in BUILD/test/sdk-boot/ are as sdk-test.py makes them: a
component's directory, the unpacked archive and a Makefile. slophello must boot as PID 1. The
other boots must fail, each for its own reason: a script that prints the success line in several
ways and exits 1, one that is killed, one that hangs, a test image without a script, and a PID 1
that prints the expected text in a longer line. A program slopinit must run as /init: with this
build's slopinit a boot test passes, with slophello in its place it fails.

Without KERNEL every repository must fetch the kernel that kernel.lock in the SDK pins and boot that
copy, with it that one (D-288). The report of each boot names the file that QEMU got.

Environment: that of sdk-test.py, SLOPCC_DOWNLOADS, and optionally KERNEL with MODULES_ROOT, TIMEOUT
and QEMU_ACCEL. For sdk-kernel-test.py: SDK_BOOT_ONLY=slophello makes only that repository and its boot,
in BUILD/test/sdk-boot-only/, and SDK_BOOT_LOCK is a file that replaces its SDK's kernel.lock, also in
the SDK's SHA256SUMS.
"""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

spec = importlib.util.spec_from_file_location(
    "repositories", Path(__file__).with_name("component-repository-test.py"))
repositories = importlib.util.module_from_spec(spec)
spec.loader.exec_module(repositories)
sdk_test = repositories.sdk_test

ONLY = os.environ.get("SDK_BOOT_ONLY")
WORK = sdk_test.BUILD / "test" / ("sdk-boot-only" if ONLY else "sdk-boot")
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
SLOPBOX = "".join(f"$(eval $(call BOOT_TEST,{name},{name}.sl,slopbox))\n"
                  for name in (*SCRIPTS, "absent")) + """
define BASE_ONLY
boot-test-base-only: $(BUILD)/.audit-slopbox $(PINNED_KERNEL)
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
# What differs from `run-tests` and the line of boot.sl. sloplibc's and spam's other suites are in
# this repository's run-tests anyway: the target, a line on the console and a part of what make prints.
RUN = {
    "sloplibc": ("run-test-libc", "libc-test: PASS", "QEMU boot (libc-test): PASS"),
    "spam": ("boot-test-spam", PASS, "boot-test-spam: PASS"),
    # Two boots each: as PID 1 they must give up, and boot.sl starts them as another process.
    "slopsetup": ("run-tests", "Setup failed. Powering off; retry on next boot.",
                          "boot-test-slopsetup: PASS"),
}
# The components whose own repository boots them.
OWN = [name for name in repositories.components()
         if name in RUN or (repositories.ROOT / "tests" / name / "boot.sl").is_file()]
# Repository, target, more arguments for make, whether it passes, a whole line of the serial log
# and a part of what make prints.
BOOTS = [
    ("slopbox", "boot-test-hangs", ["TIMEOUT=30"], False,
     "[test] hanging", "did not exit within 30s"),
    *((f"own/{name}/repository", target, [], True, line, message) for name in OWN
      for target, line, message in [RUN.get(name, ("run-tests", PASS, f"boot-test-{name}: PASS"))]),
    ("slopbox", "boot-test-imitates", [], False,
     "[result] boot-test: FAIL (exit status 1)", "FAIL"),
    ("slopbox", "boot-test-killed", [], False,
     "[result] boot-test: FAIL (killed by signal 9)", "FAIL"),
    ("slopbox", "boot-test-base-only", [], False,
     "[test] slopsh: /test: No such file or directory", "FAIL"),
    ("slophello", "boot-test-slophello", [], True, "Slopinux slophello: boot ok", "PASS"),
    ("slophello-part", "boot-test-slophello", [], False, "Slopinux slophello: boot ok", "FAIL"),
    ("slopinit", "boot-test-slopinit", [], True, PASS, "boot-test-slopinit: PASS"),
    ("slopinit-other", "boot-test-slopinit", [], False, "Slopinux slophello: boot ok", "FAIL"),
]


def make(repository, *args):
    kernel = ("KERNEL", "MODULES_ROOT") if os.environ.get("KERNEL") else ()
    settings = [f"{n}={os.environ[n]}" for n in (*kernel, "TIMEOUT", "QEMU_ACCEL") if os.environ.get(n)]
    # A component in C, the SDK's spam included, may not need Rust.
    rust = any(path.suffix == ".rs" for part in ("src", "rust")
               for path in (WORK / repository).glob(f"*/{part}/*"))
    return sdk_test.make(WORK / repository, *(() if rust else ("RUSTC=/no/rustc",)), *settings,
                         *args, variables={"SLOPCC_DOWNLOADS": os.environ["SLOPCC_DOWNLOADS"]})


def pinned_kernel():
    """The kernel that this repository's lock names, from the archive with that SHA-256."""
    sys.path.insert(0, str(repositories.ROOT / "scripts"))
    found = importlib.util.spec_from_file_location("kernel_pin", repositories.ROOT / "scripts/kernel-pin.py")
    kernel_pin = importlib.util.module_from_spec(found)
    found.loader.exec_module(kernel_pin)
    pin = kernel_pin.release.PIN.fullmatch((repositories.ROOT / "scripts/kernel.lock").read_bytes())
    digest, url = (part.decode() for part in pin.groups())
    return kernel_pin.read(kernel_pin.slopcc_pin.fetch(digest, url, Path(os.environ["SLOPCC_DOWNLOADS"])))[1]


def kernel_problems(repository, report, pinned):
    """What is wrong with the file that QEMU got. pinned is None if KERNEL was given."""
    used = Path(re.search(r"^kernel: (.*)$", report, re.M)[1])
    expected = Path(os.environ["KERNEL"]) if pinned is None else WORK / repository / "build/kernel/vmlinuz"
    if used != expected:
        return [f"booted the kernel {used}, not {expected}"]
    if pinned is not None and used.read_bytes() != pinned:
        return [f"{used} is not the kernel that scripts/kernel.lock pins"]
    return []


def boot(pinned, repository, target, args, passes, line, message):
    """(name, the problems found, the qemu-timing line)"""
    status, output = make(repository, target, *args)
    name = f"{repository}: {target}"
    timing = "\n".join(re.findall(r"^qemu-timing: .*$", output, re.M))
    # Of several boots, the one that message names.
    found = re.search(rf"^.*{re.escape(message)}.*(log|report): (\S+)$", output, re.M)
    log = found and Path(found[2])
    if log and found[1] == "report":
        log = Path(re.search(r"^log: (.*)$", log.read_text(), re.M)[1])
    if not log:
        return name, [f"no boot: {output}"], timing
    console = log.read_text(errors="replace")
    report = log.parent.with_name("reports") / f"{log.stem}.txt"
    problems = kernel_problems(repository, report.read_text(), pinned)
    if (status == 0) != passes:
        problems.append("passed" if status == 0 else "failed")
    if line not in (text.rstrip("\r") for text in console.split("\n")):
        problems.append(f"no line '{line}' on the console")
    if message not in output:
        problems.append(f"make does not say '{message}'")
    return name, problems and [*problems, output, console], timing


def only_slophello(pinned):
    sdk_test.repository(WORK / "slophello", ["slophello"],
                        SLOPHELLO % "Slopinux slophello: boot ok")
    if os.environ.get("SDK_BOOT_LOCK"):
        lock, sums = (WORK / "slophello/sdk" / name for name in ("kernel.lock", "SHA256SUMS"))
        shutil.copy(os.environ["SDK_BOOT_LOCK"], lock)
        digest = hashlib.sha256(lock.read_bytes()).hexdigest()
        changed, count = re.subn(r"(?m)^[0-9a-f]{64}(?=  kernel\.lock$)", digest, sums.read_text())
        assert count == 1
        sums.write_text(changed)
    name, problems, timing = boot(pinned, *next(case for case in BOOTS if case[0] == ONLY))
    print("\n".join(filter(None, [timing, *problems])))
    print(f"sdk-boot-test: {'FAIL' if problems else 'PASS'} (only {name})")
    return bool(problems)


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    pinned = None if os.environ.get("KERNEL") else pinned_kernel()
    if ONLY:
        return only_slophello(pinned)
    sdk_test.repository(WORK / "slopbox", ["slopbox"], SLOPBOX)
    for name in OWN:
        (WORK / "own" / name).mkdir(parents=True)
        repository = repositories.write(WORK / "own" / name, name)
        (repository / "build").mkdir(exist_ok=True)
        for archive in (sdk_test.ARCHIVE, *repositories.LIBRARIES):
            shutil.copy(archive, repository / "build")  # so that make need not download it
        for header in repositories.HEADERS:
            there = repository / header.relative_to(repositories.ROOT)
            there.parent.mkdir(parents=True)
            shutil.copy(header, there)
    for name, text in SCRIPTS.items():
        (WORK / "slopbox" / f"{name}.sl").write_text(text)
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
    for name in ("slopbox", "slophello", "slophello-part"):
        status, output = make(name, f"{WORK / name}/build/.audit-{name.removesuffix('-part')}")
        if status != 0:
            report(name, [output])
    spam = subprocess.run([WORK / "slopbox/sdk/bin/spam", "--help"], text=True,
                          capture_output=True)
    report("the SDK's spam on this host",
           [] if spam.returncode == 0 and "spam" in spam.stdout else [spam.stdout + spam.stderr])
    status, output = make("slopbox", "boot-test-absent")
    report("a script file that does not exist",
           [] if status != 0 and "No rule to make target 'absent.sl'" in output else [output])
    if not failed:
        with ThreadPoolExecutor(3) as pool:
            for result in pool.map(lambda args: boot(pinned, *args), BOOTS):
                report(*result)
    lines.append(f"sdk-boot-test: {'FAIL' if failed else 'PASS'} ({len(BOOTS)} boots with "
                 f"{'the pinned kernel' if pinned else os.environ['KERNEL']})")
    text = "\n".join(lines)
    print(text)
    reports = sdk_test.BUILD / "reports"
    reports.mkdir(exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    (reports / f"sdk-boot-{stamp}-{os.getpid()}.txt").write_text(text + "\n")
    return failed


if __name__ == "__main__":
    sys.exit(main())
