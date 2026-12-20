"""Separate interactive demo, offline TLS fixture and opt-in live catalog probe."""
from contextlib import nullcontext
import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
import tempfile
import time

INSTALL = "spam install /slopai.slpkg --key /publisher.pub"
PATH = "export PATH=/var/lib/spam/profiles/default/current/tree/bin:/bin"


def exercise(vm, live):
    def command(line="", until=b"slopsh$ ", expect=b""):
        if line:
            vm.stdin.write((line + "\n").encode())
            vm.stdin.flush()
        deadline = time.monotonic() + 40
        out = bytearray()
        while until not in out:
            if not select.select([vm.stdout], [], [], max(0, deadline - time.monotonic()))[0]:
                raise TimeoutError(out[-500:])
            chunk = os.read(vm.stdout.fileno(), 4096)
            if not chunk:
                raise RuntimeError(out[-500:])
            out.extend(chunk)
            if until != b"slopsh$ " and b"slopsh$ " in out:
                raise RuntimeError(out[-500:])
        if expect not in out or b"dummy-token" in out:
            raise RuntimeError(out[-500:])
        if line:
            print(out.partition(b"\n")[2].partition(b"slopsh$ ")[0].decode(errors="replace").strip())
        return out

    command()
    command(PATH)
    command("slopai --help", expect=b"No such file")
    command(INSTALL, expect=b"install /slopai.slpkg complete")
    if live:
        output = command("slopai models")
        if b"slopai:" in output or len(output.splitlines()) < 4:
            raise RuntimeError("live catalog unavailable")
    else:
        command("slopai models", expect=b"fixture-chat")
        command("slopai --ca /etc/other.pem ask fixture-chat Bad", b"(hidden): ")
        command("dummy-token", expect=b"TLS handshake failed")
        command("slopai chat fixture-chat", b"(hidden): ")
        command("dummy-token", b"you> ")
        command('Explain "C"', b"you> ", b"first answer")
        command("More", b"you> ", b"second answer")
        command("/new", b"you> ")
        command("Reset", b"you> ", b"fresh answer")
        command("/quit")
        command("slopai ask fixture-chat Bad", b"(hidden): ")
        command("dummy-token", expect=b"401: invalid")
        command("slopai agent fixture-chat", b"(hidden): ")
        command("dummy-token", b"you> ")
        execute = b"Execute locally? [yes/no] "
        share = b"Send this result to Go? [yes/no] "
        command("Tools", execute, b"echo created > ai-test.txt")
        command("yes", share, b"ready")
        command("yes", execute, b"[local read_file] ai-test.txt")
        command("yes", share, b"created")
        command("yes", execute, b"echo changed > ai-test.txt")
        command("no", execute, b"echo private")
        command("yes", share, b"private")
        command("no", execute, b"../ai-test.txt")
        command("yes", share, b"only relative paths")
        command("yes", execute, b"[local read_file] ai-test.txt")
        command("yes", share, b"created")
        command("yes", execute, b"echo seventh")
        command("yes", share, b"seventh")
        command("yes", b"you> ", b"agent finished")
        command("/new", b"you> ")
        command("Limits", execute, b"cat /dev/zero")
        command("yes", share, b"output exceeds 16 KiB")
        command("yes", execute, b"cat /dev/zero > /dev/null")
        command("yes", share, b"shell timed out")
        command("yes", execute, b"echo recovered")
        command("yes", share, b"exit 7")
        command("yes", b"you> ", b"agent finished")
        command("/quit")
        command("slopai agent fixture-chat --yolo", b"(hidden): ", b"YOLO")
        command("dummy-token", b"you> ")
        output = command("Automatic", b"you> ", b"budget summary")
        if b"[yes/no]" in output or output.count(b"[local result]") != 32:
            raise RuntimeError("unexpected tool count or approval prompt")
        command("Again", b"you> ", b"still running")
        command("/quit")
    command("spam remove slopai", expect=b"remove slopai complete")
    vm.stdin.write(b"slopctl poweroff\n")
    vm.stdin.flush()
    if vm.wait(timeout=15):
        raise RuntimeError("QEMU failed")


def main(mode, kernel, ca, config):
    build = Path(os.environ["BUILD"])
    root = build / "slopai"
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        stage = Path(tmp)
        etc = stage / "overlay/etc"
        etc.mkdir(parents=True)
        if mode == "run-test-slopai":
            from provider import fixture
            server = fixture(stage, etc)
        else:
            shutil.copyfile(ca, etc / "slopai.pem")
            server = nullcontext("")
        with server as net:
            env = os.environ.copy()
            env["SLOPINIT_OVERLAY"] += f" {etc.parent}"
            image = stage / "demo.cpio"
            subprocess.run(["scripts/make-slopinit-initramfs.sh", build / "bin", config,
                            image, stage / "rootfs"], env=env, check=True)
            cmd = ["qemu-system-x86_64", "-m", "512", "-accel", "kvm", "-accel", "tcg",
                   "-display", "none", "-monitor", "none", "-serial", "stdio", "-no-reboot",
                   "-nic", "user,model=virtio-net-pci" + net, "-kernel", kernel, "-initrd", image,
                   "-append", "console=ttyS0 quiet panic=1"]
            if mode == "run-slopai":
                print(f"{INSTALL}\n{PATH}\nslopai models\nslopai chat kimi-k3", flush=True)
                subprocess.run(cmd, check=True)
                return
            with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as vm:
                try:
                    exercise(vm, mode == "run-live-slopai")
                finally:
                    if vm.poll() is None:
                        vm.terminate()
            print(mode + ": PASS")


if __name__ == "__main__":
    main(*sys.argv[1:])
