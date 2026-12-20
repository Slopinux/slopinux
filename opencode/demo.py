"""Private QEMU serial link to the host's OpenCode CLI. No network listener."""
import argparse
import os
from pathlib import Path
import select
import socket
import subprocess
import threading
import time


def invoke(work, prompt, env, model):
    args = ["opencode", "--version"]
    if prompt:
        args = ["opencode", "run", "--standalone"]
        if model:
            args.extend(["--model", model])
        args.extend(["--", prompt])
    try:
        with subprocess.Popen(args, cwd=work, env=env, stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
            output = bytearray()
            deadline = time.monotonic() + 150
            try:
                while True:
                    remaining = max(0, deadline - time.monotonic())
                    if not select.select([proc.stdout], [], [], remaining)[0]:
                        return 1, b"OpenCode timed out\n"
                    chunk = os.read(proc.stdout.fileno(), 4096)
                    if not chunk:
                        break
                    output.extend(chunk)
                    if len(output) > 65535:
                        return 1, b"OpenCode reply exceeds 65535 bytes\n"
                code = proc.wait(timeout=max(0, deadline - time.monotonic()))
            finally:
                if proc.poll() is None:
                    proc.kill()
    except (OSError, subprocess.TimeoutExpired) as error:
        return 1, (type(error).__name__ + ": cannot run host OpenCode\n").encode()
    return code if code >= 0 else 1, output.replace(b"\033[0m", b"")


def bridge(sock, work, env, model):
    with sock, sock.makefile("rb") as stream:
        while len(header := stream.read(2)) == 2:
            length = int.from_bytes(header, "big")
            if length > 4096:
                return
            data = stream.read(length)
            if len(data) != length:
                return
            try:
                prompt = data.decode()
                if "\0" in prompt:
                    raise ValueError
                status, text = invoke(work, prompt, env, model)
            except ValueError:
                status, text = 2, b"Invalid prompt\n"
            sock.sendall(bytes([status]) + len(text).to_bytes(2, "big") + text)


INSTALL = "spam install /opencode.slpkg --key /publisher.pub"
PATH = "export PATH=/var/lib/spam/profiles/default/current/tree/bin:/bin"


def exercise(vm):
    def command(line):
        if line:
            vm.stdin.write((line + "\n").encode())
            vm.stdin.flush()
        deadline = time.monotonic() + 60
        output = bytearray()
        while b"slopsh$ " not in output:
            if not select.select([vm.stdout], [], [], max(0, deadline - time.monotonic()))[0]:
                raise TimeoutError(output[-1500:])
            chunk = os.read(vm.stdout.fileno(), 4096)
            if not chunk:
                raise RuntimeError(output[-1500:])
            output.extend(chunk)
        if line:
            print(output.partition(b"\n")[2].partition(b"slopsh$ ")[0].decode(errors="replace").strip())
        return output

    command("")
    command(PATH)
    if b"No such file or directory" not in command("opencode --help"):
        raise RuntimeError("client present before installation")
    if b"install /opencode.slpkg complete" not in command(INSTALL):
        raise RuntimeError("SPAM installation failed")
    version = subprocess.check_output(["opencode", "--version"]).strip()
    if not version or version not in command("opencode --version"):
        raise RuntimeError("guest did not return the host CLI version")
    if b"SERIAL_OK" not in command('echo Slopinux | opencode run --stdin "Ping from"'):
        raise RuntimeError("missing model response")
    if b"remove opencode complete" not in command("spam remove opencode"):
        raise RuntimeError("SPAM removal failed")
    if b"No such file or directory" not in command("opencode --help"):
        raise RuntimeError("client present after removal")
    vm.stdin.write(b"slopctl poweroff\n")
    vm.stdin.flush()
    if vm.wait(timeout=15):
        raise RuntimeError("QEMU failed")


def boot(args, work, env, model=None):
    host, guest = socket.socketpair()
    cmd = ["qemu-system-x86_64", "-m", "512", "-accel", "kvm", "-accel", "tcg",
           "-display", "none", "-monitor", "none", "-no-reboot", "-nic", "none",
           "-kernel", args.kernel, "-initrd", args.image, "-append", "console=ttyS0 quiet",
           "-serial", "stdio", "-chardev", f"socket,id=oc,fd={guest.fileno()}",
           "-serial", "chardev:oc"]
    pipe = subprocess.PIPE if args.test else None
    with guest, subprocess.Popen(cmd, pass_fds=(guest.fileno(),), stdin=pipe, stdout=pipe) as vm:
        guest.close()
        threading.Thread(target=bridge, args=(host, work, env, model), daemon=True).start()
        try:
            if args.test:
                exercise(vm)
            else:
                print(f"Host agent workspace: {work}\n{INSTALL}\n{PATH}\nopencode --version", flush=True)
                raise SystemExit(vm.wait())
        finally:
            if vm.poll() is None:
                vm.terminate()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("kernel")
    parser.add_argument("image", type=Path)
    parser.add_argument("--test", action="store_true")
    args = parser.parse_args()
    if args.test:
        from tests.provider import provider
        with provider(args.image.parent) as (work, env):
            boot(args, work, env, "fixture/echo")
    else:
        work = args.image.parent / "work"
        work.mkdir(mode=0o700, exist_ok=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith("OPENCODE_")}
        env["NO_COLOR"] = "1"
        boot(args, work, env, os.environ.get("OPENCODE_MODEL"))
