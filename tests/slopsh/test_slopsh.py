"""Shell language, process, and terminal checks with the real slopbox."""

import errno
import fcntl
import os
from pathlib import Path
import pwd
import random
import re
import resource
import select
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import termios
import time
import unittest


ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
SUFFIX = "-ubsan" if os.environ.get("SLOPSH_UBSAN") == "1" else ""
SHELL = BUILD / "bin" / f"slopsh{SUFFIX}"
BOX = BUILD / "bin" / "slopbox"
FAULT_SHELL = BUILD / "bin" / f"slopsh-fault-test{SUFFIX}"
# The real spam (Rust, built by rustc) for the completion hook test; SLOPSH_SPAM names it
# when BUILD is a build without Rust programs (the slopcc build, Stage 8 #14j). Resolve it
# because the test creates the symlink in its work directory below BUILD, not the cwd.
SPAM = Path(os.environ.get("SLOPSH_SPAM", BUILD / "bin" / "spam")).resolve()
# The limit of one run of the shell, in seconds. The slopcc build's target passes a longer
# one: its code is not optimised (Stage 8 #14j, D-149).
RUN_LIMIT = os.environ.get("SLOPSH_TEST_RUN_LIMIT") or "5"
if not re.fullmatch(r"[1-9][0-9]*", RUN_LIMIT):
    print(f"slopsh-test: SLOPSH_TEST_RUN_LIMIT={RUN_LIMIT!r}: expected a positive integer",
          file=sys.stderr)
    sys.exit(2)
RUN_LIMIT = int(RUN_LIMIT)
SH_ARGUMENT_BYTES = 131072
NO_JOB_CONTROL = b"slopsh: no job control: not the terminal's foreground process group\r\n"
ANSI_SEQUENCE = re.compile(rb"\x1b\[[0-9;]*[A-Za-z]")


def process_alive(pid):
    """Whether `pid` exists and is not a zombie."""
    try:
        fields = Path(f"/proc/{pid}/stat").read_text()
    except FileNotFoundError:
        return False
    return fields.rsplit(")", 1)[1].split()[0] not in ("Z", "X")


def ended_or_stopped(pid):
    """Whether `pid` has nothing left to do: its parent can collect a new state now."""
    try:
        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] in "TZX"
    except (FileNotFoundError, ProcessLookupError):
        return True


def asleep(pid):
    """Whether `pid` waits for something: for input, a child or a signal."""
    return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] == "S"


def executable_file(path):
    """Whether `path` (followed, also across mount namespaces) is an executable file."""
    status = os.stat(path)
    return stat.S_ISREG(status.st_mode) and status.st_mode & 0o111 != 0


def visible(data):
    """Drop ANSI cursor and colour sequences so a prompt can be compared."""
    return ANSI_SEQUENCE.sub(b"", data)


class Terminal:
    """slopsh on a pseudo-terminal, as its controlling terminal (a session leader)."""

    def __init__(self, test, env, cwd, columns=0, shell=SHELL):
        self.test = test
        self.shell = Path(shell).resolve()      # as /proc/PID/exe names it
        self.primary, secondary = os.openpty()
        if columns:
            fcntl.ioctl(secondary, termios.TIOCSWINSZ, struct.pack("HHHH", 24, columns, 0, 0))

        def controlling_terminal():
            fcntl.ioctl(0, termios.TIOCSCTTY, 0)

        self.child = subprocess.Popen([shell], stdin=secondary, stdout=secondary,
                                      stderr=secondary, env=env, cwd=cwd,
                                      start_new_session=True,
                                      preexec_fn=controlling_terminal)
        os.close(secondary)
        self.output = b""

    def read_until(self, marker, timeout=5):
        """Returns everything read since the last call, up to and including marker."""
        deadline = time.monotonic() + timeout
        while marker not in self.output:
            remaining = deadline - time.monotonic()
            ready = remaining > 0 and select.select([self.primary], [], [], remaining)[0]
            self.test.assertTrue(ready, f"waiting for {marker!r}: {self.output!r}")
            try:
                self.output += os.read(self.primary, 4096)
            except OSError as error:
                self.test.assertEqual(error.errno, errno.EIO, self.output)
                self.test.fail(f"terminal closed waiting for {marker!r}: {self.output!r}")
        end = self.output.index(marker) + len(marker)
        text, self.output = self.output[:end], self.output[end:]
        return text

    def run(self, line, marker=b"slopsh$ "):
        """Types a line and returns the output up to the next prompt."""
        os.write(self.primary, line + b"\n")
        return self.read_until(marker)

    def send(self, data):
        os.write(self.primary, data)

    def notice(self, text, output):
        """Checks that slopsh reports `text` about a job as soon as it can. `output` has the
        job's process ID and is what the command that started or listed the job printed: slopsh
        may have reported it there. If not, it does so before the first prompt after the end or
        the stop of the process."""
        job = int(re.search(rb"\[\d+\] (?:\+ )?(\d+)", output)[1])
        self.test.wait_for(lambda: ended_or_stopped(job),
                           f"process {job} to end or stop: {output!r}")
        if text not in output:
            output += self.run(b"")
        self.test.assertIn(text, output)

    def foreground(self, count=1):
        """Waits until a job of `count` programs has started and owns the terminal."""
        def started():
            group = os.tcgetpgrp(self.primary)
            programs = 0
            for entry in Path("/proc").glob("[0-9]*"):
                try:
                    if os.getpgid(int(entry.name)) == group:
                        programs += os.readlink(entry / "exe") != str(self.shell)
                except (FileNotFoundError, ProcessLookupError, PermissionError):
                    pass
            return group != self.child.pid and programs == count
        self.test.wait_for(started, f"{count} programs in the foreground")

    def at_prompt(self):
        """Whether slopsh has handled all its input and waits for more, so that it prints
        nothing further by itself. It must sleep all the time that the checks take: with as
        many voluntary switches after them as before."""
        def sleeping():
            status = Path(f"/proc/{self.child.pid}/status").read_text()
            return re.findall(r"^(?:State|voluntary_ctxt_switches):\s*(\w+)", status, re.M)

        before = sleeping()
        try:
            with open(f"/proc/{self.child.pid}/fd/0", "rb", buffering=0,
                      opener=lambda path, flags: os.open(path, flags | os.O_NOCTTY)) as tty:
                unread = select.select([tty], [], [], 0)[0]
            shell = os.readlink(f"/proc/{self.child.pid}/exe")
        except FileNotFoundError:              # it has ended; read_prompt() reports that
            return False
        return (before[0] == "S" and not unread and shell == str(self.shell)
                and os.tcgetpgrp(self.primary) == self.child.pid and sleeping() == before)

    def read_prompt(self, timeout=10):
        """Returns everything slopsh prints until it waits at its prompt, however late."""
        deadline = time.monotonic() + timeout
        while True:
            done = self.at_prompt()
            while select.select([self.primary], [], [], 0)[0]:
                try:
                    self.output += os.read(self.primary, 4096)
                except OSError as error:
                    self.test.assertEqual(error.errno, errno.EIO, self.output)
                    self.test.fail(f"terminal closed before a prompt: {self.output!r}")
            if done:
                break
            self.test.assertLess(time.monotonic(), deadline,
                                 f"waiting for a prompt: {self.output!r}")
            time.sleep(0.01)
        text, self.output = self.output, b""
        return text

    def read_for(self, seconds):
        """Read what is available for a short while, then return and clear it."""
        deadline = time.monotonic() + seconds
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            ready = select.select([self.primary], [], [], remaining)[0]
            if not ready:
                break
            try:
                self.output += os.read(self.primary, 4096)
            except OSError as error:
                self.test.assertEqual(error.errno, errno.EIO, self.output)
                break
        text, self.output = self.output, b""
        return text

    def close(self):
        if self.child.poll() is None:
            self.child.kill()
        self.child.wait(timeout=5)
        os.close(self.primary)


class SlopshTests(unittest.TestCase):
    def setUp(self):
        work = BUILD / "test"
        work.mkdir(parents=True, exist_ok=True)
        directory = tempfile.TemporaryDirectory(prefix="slopsh-", dir=work)
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)
        for name in ("slopbox", "printf", "env", "cat", "wc"):
            (self.work / name).symlink_to(BOX)
        self.env = {"PATH": str(self.work), "INHERITED": "parent"}

    def run_shell(self, *args, data=b"", env=None, shell=SHELL, cwd=None):
        return subprocess.run([shell, *args], input=data, capture_output=True,
                              env=self.env if env is None else env, cwd=cwd or self.work,
                              timeout=RUN_LIMIT)

    def wait_for(self, condition, what, limit=10):
        """Waits until condition() is true. A fixed time is too short on a busy machine."""
        deadline = time.monotonic() + limit
        while not condition():
            self.assertLess(time.monotonic(), deadline, f"waiting for {what}")
            time.sleep(0.01)

    def command(self, text, *args, data=b"", status=0, output=None, diagnostic=None):
        result = self.run_shell("-c", text, *args, data=data)
        self.assertEqual(result.returncode, status, result)
        if output is not None:
            self.assertEqual(result.stdout, output)
        if diagnostic is not None:
            self.assertIn(diagnostic, result.stderr)
        else:
            self.assertEqual(result.stderr, b"")
        return result

    def editor_terminal(self, columns=0, shell=SHELL, **variables):
        terminal = Terminal(self, dict(self.env, TERM="xterm", **variables), self.work, columns,
                            shell)
        self.addCleanup(terminal.close)
        terminal.read_until(b"slopsh$ ")
        return terminal

    def test_sources_need_only_public_headers(self):
        # slopsh must build against an installed sloplibc (docs/DECENTRALIZATION.md):
        # its own headers and sloplibc's public ones, not sloplibc's internal ones. In
        # slopsh's own repository sloplibc is in the SDK; sdk/include also has other headers.
        sloplibc = ROOT / "sdk" / "source" / "sloplibc"
        if not sloplibc.is_dir():
            sloplibc = ROOT / "sloplibc"
        sources = sorted((ROOT / "slopsh").glob("*.[ch]"))
        self.assertGreater(len(sources), 30)
        private = []
        for source in sources:
            for line in source.read_text().splitlines():
                if not re.match(r"\s*#\s*include\b", line):
                    continue
                name = re.match(r'\s*#\s*include\s*(?:"([^"]+)"|<([^>]+)>)', line)
                own, public = name.groups() if name else (None, None)
                if not (own and (ROOT / "slopsh" / own).is_file() and "/" not in own or
                        public and ".." not in public and
                        (sloplibc / "include" / public).is_file()):
                    private.append(f"{source.name}: {line.strip()}")
        self.assertEqual(private, [])

    def test_editor_inline_and_multiline(self):
        session = self.editor_terminal()
        # Delete in the middle, insert, append, move to the beginning and restore.
        result = session.run(b"rintf '<%s>\\n' abXd\x1b[D\x1b[D\x1b[3~c"
                             b"\x1b[H" b"p" b"\x1b[F" b"e")
        self.assertIn(b"\r\n<abcde>\r\n", result)
        # Up at the continuation prompt edits the earlier physical line.
        session.send(b"printf '<%s>\\n' 'bad\n")
        session.read_until(b"\r\n> ")
        session.send(b"\x1b[A\x05\x7f\x7f\x7fgood\x1b[B")
        result = session.run(b"end'")
        self.assertIn(b"\r\n<good\r\nend>\r\n", result)
        # Ctrl-C discards every line of an incomplete command.
        session.send(b"printf '%s' 'cancelled\n")
        session.read_until(b"\r\n> ")
        session.send(b"\x03")
        session.read_until(b"slopsh$ ")
        self.assertIn(b"\r\n<130>\r\n", session.run(b"printf '<%s>\\n' \"$?\""))
        # Literal tabs are still available for <<-.
        session.send(b"cat <<-EOF\n")
        session.read_until(b"\r\n> ")
        session.send(b"\x16\ttext\n")
        session.read_until(b"\r\n> ")
        self.assertIn(b"\r\ntext\r\n", session.run(b"\x16\tEOF"))

    def test_editor_history_search_and_persistence(self):
        session = self.editor_terminal(HOME=str(self.work))
        for word in (b"old", b"new"):
            self.assertIn(b"\r\n<" + word + b">\r\n",
                          session.run(b"printf '<%s>\\n' " + word))
        # Up/down save and restore the draft (including its insertion point).
        self.assertIn(b"\r\n<draft>\r\n",
                      session.run(b"printf '<%s>\\n' drft\x1b[D\x1b[D\x1b[A\x1b[B" b"a"))
        session.send(b"\x12printf\x12\x12")
        session.read_until(b"search: printf printf '<%s>\\n' old")
        session.send(b"\n")  # accept the match for editing, then submit it
        self.assertIn(b"\r\n<old>\r\n", session.run(b""))
        session.send(b"printf '<%s>\\n' kept\x12unfindable")
        session.read_until(b"no match: unfindable")
        self.assertIn(b"\r\n<kept>\r\n", session.run(b"\x07"))
        session.send(b"printf '<%s>\\n' 'saved\n")
        session.read_until(b"\r\n> ")
        self.assertIn(b"\r\n<saved\r\nentry>\r\n", session.run(b"entry'"))
        session.run(b"set -o nolog")
        session.run(b"printf '%s' excluded")
        session.send(b"exit\n")
        self.assertEqual(session.child.wait(timeout=5), 0)
        history = self.work / ".slopsh_history"
        self.assertEqual(history.stat().st_mode & 0o777, 0o600)
        self.assertNotIn(b"excluded", history.read_bytes())
        second = self.editor_terminal(HOME=str(self.work))
        self.assertIn(b"\r\n<saved\r\nentry>\r\n", second.run(b"\x1b[A\x1b[A"))

    def test_editor_history_refuses_unsafe_snapshot(self):
        history = self.work / ".slopsh_history"
        target = self.work / "private"
        target.write_bytes(b"exit 71\0")
        target.chmod(0o600)
        history.symlink_to(target)
        session = self.editor_terminal(HOME=str(self.work))
        self.assertIn(b"\a", session.run(b"\x1b[A"))
        self.assertIn(b"\r\n<ok>\r\n", session.run(b"printf '<%s>\\n' ok"))
        self.assertTrue(history.is_symlink())
        self.assertEqual(target.read_bytes(), b"exit 71\0")

    def test_editor_history_merges_sessions_and_evicts_old_entries(self):
        history = self.work / ".slopsh_history"
        history.write_bytes(b"".join(f"printf '%s' item{i:03}\0".encode() for i in range(100)))
        history.chmod(0o600)
        first = self.editor_terminal(HOME=str(self.work))
        second = self.editor_terminal(HOME=str(self.work))
        first.send(b"printf '%s' first\n")
        second.send(b"printf '%s' second\n")
        first.read_until(b"slopsh$ ")
        second.read_until(b"slopsh$ ")
        entries = history.read_bytes().split(b"\0")
        self.assertEqual(len(entries), 101)
        self.assertEqual(entries[0], b"printf '%s' item002")
        self.assertCountEqual(entries[-3:], [b"printf '%s' first", b"printf '%s' second", b""])

    def test_editor_history_lock_is_retried_only_when_interrupted(self):
        history = self.work / ".slopsh_history"
        for fault, saved in (("EIO", False), ("EINTR", True)):
            with self.subTest(fault=fault):
                session = self.editor_terminal(shell=FAULT_SHELL, HOME=str(self.work),
                                               SLOPSH_TEST_FLOCK_ERROR=fault)
                self.assertIn(b"\r\n<ok>\r\n", session.run(b"printf '<%s>\\n' ok"))
                self.assertEqual(history.exists(), saved)
        self.assertEqual(history.read_bytes(), b"printf '<%s>\\n' ok\0")

    def test_editor_unknown_terminal_size_means_80_columns(self):
        # One column would select the plain reader, which writes no escape sequences.
        session = self.editor_terminal(columns=1, shell=FAULT_SHELL,
                                       SLOPSH_TEST_WINSIZE_ERROR="1")
        self.assertIn(b"\x1b[", session.run(b"printf ok"))

    def test_editor_restores_modes_for_trap_read_and_exit(self):
        session = self.editor_terminal()
        edit_flags = termios.ICANON | termios.ECHO
        self.assertEqual(termios.tcgetattr(session.primary)[3] & edit_flags, 0)
        session.run(b"""trap 'printf "ready-%s\\n" trap; read x; printf "<%s>\\n" "$x"' USR1""")
        session.send(b"printf '<%s>\\n' draft")
        session.read_until(b"draft")
        session.child.send_signal(signal.SIGUSR1)
        session.read_until(b"\r\nready-trap\r\n")
        self.assertEqual(termios.tcgetattr(session.primary)[3] & edit_flags, edit_flags)
        session.send(b"baX\x7fd\n")
        session.read_until(b"\r\n<bad>\r\n")
        session.read_until(b"slopsh$ ")
        self.assertIn(b"\r\n<draft>\r\n", session.run(b""))
        session.send(b"exit\n")
        self.assertEqual(session.child.wait(timeout=5), 0)
        self.assertEqual(termios.tcgetattr(session.primary)[3] & edit_flags, edit_flags)

    def test_editor_rejects_oversized_recalled_line(self):
        history = self.work / ".slopsh_history"
        history.write_bytes(b"exit 71 #" + b"x" * 16384 + b"\0")
        history.chmod(0o600)
        session = self.editor_terminal(HOME=str(self.work))
        self.assertIn(b"slopsh: stdin:1:1: line too long\r\n", session.run(b"\x1b[A"))
        self.assertIn(b"\r\n<2>\r\n", session.run(b"printf '<%s>\\n' \"$?\""))

    def test_editor_completion(self):
        (self.work / "print-local").touch()  # a non-executable PATH entry is ignored
        (self.work / "dir").mkdir()
        (self.work / "dir" / "with space;exit").touch()
        (self.work / "choice-alpha").touch()
        (self.work / "choice-beta").touch()
        session = self.editor_terminal()
        self.assertIn(b"\r\n<command>\r\n", session.run(b"pri\t'<%s>\\n' command"))
        self.assertIn(b"\r\n<pipe>\r\n", session.run(b"printf '<%s>\\n' pipe | ca\t"))
        self.assertIn(b"\r\n<dir/with space;exit>\r\n",
                      session.run(b"printf '<%s>\\n' di\twi\t"))
        self.assertIn(b"\r\n<choice-beta>\r\n", session.run(b"printf '<%s>\\n' ch\tb\t"))
        result = session.run(b"printf '<%s>\\n' nomatch\t")
        self.assertIn(b"\a", result)
        self.assertIn(b"\r\n<nomatch>\r\n", result)

    # The completion hook (D-137): a fake `spam` that answers `spam completion`
    # by its first word after `completion` and otherwise prints its arguments.
    HOOK_HELPER = r"""#!/bin/sh
w=%s
[ "$1" = completion ] || { for a; do printf '<%%s>\n' "$a"; done; exit 0; }
shift
for a; do printf '%%s\0' "$a"; done > "$w/hook-args"
mode=$1
echo $$ > "$w/hook-pid"
{ [ -t 0 ] || [ -t 1 ] || [ -t 2 ]; } && echo tty > "$w/hook-tty"
read -r stat < /proc/$$/stat
set -- $stat
g=; [ "$5" = $$ ] && g=group; [ "$6" = $$ ] && [ "$7" = 0 ] && g="$g session"
echo "$g" > "$w/hook-group"
case $mode in
tty) printf '\033]0;TTYWRITE\007TTYTEXT' 2>/dev/null >/dev/tty && echo wrote > "$w/hook-ttywrite"
     printf 'install\n' ;;
sleep) while :; do :; done ;;
fds) exec "$w/cat" "$w/fifo" ;;
grand) "$w/cat" "$w/fifo" & echo $! > "$w/hook-grand"; printf 'install\n' ;;
flood) while :; do printf 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n'; done ;;
partial) printf 'install' ;;
fail) printf 'install\n'; exit 1 ;;
hostile) exec "$w/cat" "$w/hostile-output" ;;
remove) printf 'alpha\nalpine\nzeta\n' ;;
*) printf 'install\ninfo\n' ;;
esac
"""

    def hook_terminal(self, shell=SHELL, **variables):
        helper = self.work / "spam"
        helper.write_text(self.HOOK_HELPER % self.work)
        helper.chmod(0o755)
        return self.editor_terminal(shell=shell, **variables)

    def hook_arguments(self):
        path = self.work / "hook-args"
        if not path.exists():
            return None
        arguments = path.read_bytes().split(b"\0")[:-1]
        path.unlink()
        return arguments

    def test_completion_hook_runs_the_command(self):
        session = self.hook_terminal()
        self.assertIn(b"\r\n<install>\r\n", session.run(b"spam ins\t"))
        self.assertEqual(self.hook_arguments(), [b"ins"])
        # The helper's standard streams are not the terminal, and it leads its
        # own session without a controlling terminal.
        self.assertFalse((self.work / "hook-tty").exists())
        self.assertEqual((self.work / "hook-group").read_text(), "group session\n")
        # Earlier words, unescaped; candidates the prefix does not start are
        # dropped; ambiguous ones extend to their common prefix only.
        result = session.run(b"spam remove --root my\\ dir al\t")
        self.assertEqual(self.hook_arguments(), [b"remove", b"--root", b"my dir", b"al"])
        self.assertIn(b"\r\n<remove>\r\n<--root>\r\n<my dir>\r\n<alp>\r\n", result)
        # An empty word after a space is passed as an empty argument.
        self.assertIn(b"\r\n<in>\r\n", session.run(b"spam \t"))
        self.assertEqual(self.hook_arguments(), [b""])
        # A subshell's only command counts.
        self.assertIn(b"\r\n<info>\r\n", session.run(b"(spam inf\t)"))
        self.assertEqual(self.hook_arguments(), [b"inf"])

    def test_completion_hook_treats_output_as_hostile(self):
        # A terminal title escape, a space, 300 bytes, a control byte, an empty
        # line, a NUL and one valid name.
        (self.work / "hostile-output").write_bytes(
            b"\x1b]0;pwned\x07\nhas space\n" + b"0" * 300 + b"\nbad\x01x\n\nnul\x00x\ngood\n")
        session = self.hook_terminal()
        result = session.run(b"spam hostile \t")
        self.assertEqual(self.hook_arguments(), [b"hostile", b""])
        self.assertIn(b"\r\n<hostile>\r\n<good>\r\n", result)
        self.assertNotIn(b"pwned", result)
        self.assertNotIn(b"has space", result)
        # Output without a final newline or from a failed helper is ignored, and
        # the usual file completion applies.
        (self.work / "install-me").touch()
        for mode in (b"partial", b"fail"):
            result = session.run(b"spam " + mode + b" ins\t")
            self.assertEqual(self.hook_arguments(), [mode, b"ins"])
            self.assertIn(b"\r\n<" + mode + b">\r\n<install-me>\r\n", result)

    def test_completion_hook_cannot_reach_the_terminal(self):
        # The helper has no controlling terminal: opening /dev/tty fails, so a
        # title escape and text written there never reach the screen.
        session = self.hook_terminal()
        result = session.run(b"spam tty \t")
        self.assertEqual(self.hook_arguments(), [b"tty", b""])
        self.assertNotIn(b"TTYWRITE", result)
        self.assertNotIn(b"TTYTEXT", result)
        self.assertFalse((self.work / "hook-ttywrite").exists())
        self.assertIn(b"\r\n<tty>\r\n<install>\r\n", result)

    def test_completion_hook_does_not_run_an_undetached_helper(self):
        # If the helper cannot leave the shell's session it does not run; the
        # usual file completion applies.
        (self.work / "install-me").touch()
        session = self.hook_terminal(shell=FAULT_SHELL, SLOPSH_TEST_SETSID_ERROR="1")
        result = session.run(b"spam ins\t")
        self.assertIsNone(self.hook_arguments())
        self.assertIn(b"\r\n<install-me>\r\n", result)

    def test_completion_hook_fork_failure_is_silent(self):
        # No message in the middle of the line being typed: the usual file
        # completion applies, as for every other failure of the helper.
        (self.work / "install-me").touch()
        session = self.hook_terminal(shell=FAULT_SHELL, SLOPSH_TEST_FORK_ERROR="1")
        session.send(b"spam ins\t")
        result = session.read_until(b"spam install-me")
        self.assertNotIn(b"fork", result)
        self.assertIsNone(self.hook_arguments())

    def test_completion_hook_is_bounded_in_time_and_size(self):
        session = self.hook_terminal()
        # A helper that never ends and one that writes without end are killed
        # after a second or 64 KiB; then the usual file completion applies.
        for mode in (b"sleep", b"flood"):
            target = mode + b"-target"
            (self.work / target.decode()).touch()
            started = time.monotonic()
            session.send(b"spam " + mode + b" " + mode + b"-t\t")
            session.read_until(target)
            self.assertLess(time.monotonic() - started, 4, mode)
            self.assertEqual(self.hook_arguments(), [mode, mode + b"-t"])
            pid = int((self.work / "hook-pid").read_text())
            with self.assertRaises(ProcessLookupError):
                os.kill(pid, 0)                # killed and reaped
            result = session.run(b"")
            self.assertIn(b"\r\n<" + mode + b">\r\n<" + target + b">\r\n", result)

    def test_completion_hook_output_limit_is_64_kib(self):
        # Valid names filling exactly 65,536 bytes are offered; one byte more
        # and nothing is, even though the helper exits 0 after a newline.
        (self.work / "big-target").touch()
        names = b"big-hook-name\n" * 4680
        session = self.hook_terminal()
        for size, offered in ((65536, b"big-hook-"), (65537, b"big-target")):
            output = names + b"big-hook-" + b"x" * (size - len(names) - 10) + b"\n"
            self.assertEqual(len(output), size)
            (self.work / "hostile-output").write_bytes(output)
            result = session.run(b"spam hostile big-\t")
            self.assertEqual(self.hook_arguments(), [b"hostile", b"big-"])
            self.assertIn(b"\r\n<hostile>\r\n<" + offered + b">\r\n", result, size)

    def test_completion_hook_kills_the_helpers_children(self):
        # A child of the helper keeps the output pipe open; at the time limit
        # the helper's whole process group is killed, the child included.
        os.mkfifo(self.work / "fifo")
        (self.work / "grand-target").touch()
        session = self.hook_terminal()
        session.run(b"spam grand grand-t\t")
        self.assertEqual(self.hook_arguments(), [b"grand", b"grand-t"])
        child = int((self.work / "hook-grand").read_text())
        self.addCleanup(lambda: os.kill(child, signal.SIGKILL) if process_alive(child) else None)
        deadline = time.monotonic() + 3
        while process_alive(child) and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertFalse(process_alive(child), "the helper's child survived")

    def test_completion_hook_gives_the_helper_only_the_standard_descriptors(self):
        # The helper blocks opening a FIFO after exec: every descriptor it has
        # then came from the shell without close-on-exec. On x86_64 there is none
        # above 2; an emulator (Rosetta) keeps the programs it runs open, so
        # executable files are not counted. A pipe, the terminal, a signalfd or
        # a data file is a leak.
        os.mkfifo(self.work / "fifo")
        command = [os.fsencode(self.work / "cat"), os.fsencode(self.work / "fifo")]
        session = self.hook_terminal()
        session.send(b"spam fds \t")
        leaked = None
        deadline = time.monotonic() + 3
        while leaked is None and time.monotonic() < deadline:
            try:
                pid = int((self.work / "hook-pid").read_text())
                if Path(f"/proc/{pid}/cmdline").read_bytes().split(b"\0")[:2] == command:
                    fds = [f"/proc/{pid}/fd/{fd}"
                           for fd in os.listdir(f"/proc/{pid}/fd") if int(fd) > 2]
                    leaked = [os.readlink(fd) for fd in fds if not executable_file(fd)]
            except (FileNotFoundError, ProcessLookupError, ValueError):
                pass
            time.sleep(0.01)
        self.assertEqual(leaked, [])
        session.run(b"\x15")

    def test_completion_hook_child_runs_a_chld_trap_once(self):
        # The shell's rule (docs/slopsh/README.md): a CHLD action runs once for
        # each child of the shell, as for a command substitution's.
        session = self.hook_terminal()
        session.run(b"trap 'printf \"<chld>\\n\"' CHLD")
        session.send(b"spam ins\t")
        result = session.read_until(b"<chld>") + session.read_prompt() + session.read_for(0.5)
        self.assertEqual(result.count(b"<chld>"), 1, result)
        self.assertIn(b"spam install", result)
        session.run(b"\x15")

    def test_completion_hook_runs_only_for_plain_literal_words(self):
        (self.work / "install-me").touch()
        session = self.hook_terminal()
        # Quotes, expansions, here-documents, redirections, an assignment prefix
        # and the command word itself: no helper runs.
        for line in (b"spam 'ins\t'", b"spam \"ins\t\"", b"spam $HOME\t", b"spam `x\t`",
                     b"spam 'a b' ins\t", b"spam $X ins\t", b"spam x* ins\t",
                     b"spam <<E ins\t\nE", b"spam >/dev/null ins\t", b"X=1 spam ins\t",
                     b"spa\t", b"echo spam ins\t"):
            session.run(line)
            self.assertIsNone(self.hook_arguments(), line)
        # A line with an earlier command: Tab cannot know what that command
        # changes (PATH, functions, the directory), so no helper runs. The
        # function definition comes last, as it stays defined.
        for line in (b"printf x; spam ins\t", b"printf x && spam ins\t",
                     b"printf x || spam ins\t", b"printf x | spam ins\t",
                     b"printf x & spam ins\t", b"PATH=$PATH; spam ins\t",
                     b"unset -f spam; spam() { printf '<fn>\\n'; }; spam ins\t"):
            session.run(line)
            self.assertIsNone(self.hook_arguments(), line)
        session.run(b"unset -f spam")
        session.send(b"(printf x\n")
        session.read_until(b"> ")
        session.run(b"spam ins\t)")
        self.assertIsNone(self.hook_arguments(), b"newline")
        # A shell function named spam is what the line would run: no helper.
        session.run(b"spam() { printf '<fn>\\n'; }")
        self.assertIn(b"\r\n<fn>\r\n", session.run(b"spam ins\t"))
        self.assertIsNone(self.hook_arguments())

    def test_completion_hook_with_the_real_spam(self):
        (self.work / "spam").symlink_to(SPAM)
        session = self.editor_terminal(HOME=str(self.work))
        self.assertIn(b"\r\nspam 0.1.0\r\n", session.run(b"spam --vers\t"))
        # --user: as root a bare `spam repo list` would read the host's /var/lib/spam.
        self.assertIn(b"no repositories configured", session.run(b"spam --user repo li\t"))

    def test_editor_highlights_quotes_operators_and_comments(self):
        session = self.editor_terminal()
        result = session.run(b"printf '<%s>\\n' 'a#b' | cat # comment")
        self.assertIn(b"\x1b[33m'a#b'\x1b[0m", result)
        self.assertIn(b"\x1b[36m|\x1b[0m", result)
        self.assertIn(b"\x1b[2m# comment\x1b[0m", result)
        self.assertIn(b"\r\n<a#b>\r\n", result)
        session.send(b"printf '<%s>\\n' 'first\n")
        session.read_until(b"\r\n> ")
        result = session.run(b"second'")
        self.assertIn(b"\x1b[33msecond'\x1b[0m", result)
        self.assertIn(b"\r\n<first\r\nsecond>\r\n", result)

    def test_editor_history_suggestion_requires_acceptance(self):
        session = self.editor_terminal()
        prefix = b"printf '<%s>\\n' "
        for word in (b"old", b"new"):
            session.run(prefix + word)
        session.send(prefix)
        session.read_until(b"\x1b[2mnew\x1b[0m")
        result = session.run(b"")
        self.assertIn(b"\r\n<>\r\n", result)
        self.assertNotIn(b"\r\n<new>\r\n", result)
        session.send(prefix)
        session.read_until(b"\x1b[2mnew\x1b[0m")
        self.assertIn(b"\r\n<new>\r\n", session.run(b"\x1b[C"))
        # An accepted suffix becomes part of the command recalled from history.
        self.assertIn(b"\r\n<new>\r\n", session.run(b"\x1b[A"))

    def test_editor_ignores_nul_keystroke(self):
        # Ctrl-Space sends NUL. It inserts nothing, so it must not reject the line.
        result = self.editor_terminal().run(b"printf '<%s>\\n' o\x00k")
        self.assertIn(b"\a", result)
        self.assertIn(b"\r\n<ok>\r\n", result)
        self.assertNotIn(b"NUL byte", result)

    def test_editor_accepts_only_the_visible_suggestion(self):
        # 30 columns: 21 cells after the prompt, 16 for the draft and 5 for the
        # preview, so only "abcde" of the history suffix is on the screen.
        session = self.editor_terminal(columns=30)
        prefix = b"printf '<%s>\\n' "
        session.run(prefix + b"abcdefghijklmnopqrstuvwxyz")
        session.send(prefix)
        session.read_until(b"\x1b[2mabcde\x1b[0m")
        self.assertIn(b"\r\n<abcde>\r\n", session.run(b"\x1b[C"))
        # The rest of the suffix is then offered from the newer, longer match.
        session.send(prefix + b"abcde")
        session.read_until(b"\x1b[2m")
        self.assertIn(b"\r\n<abcdefghijklmnopqrstuvwxyz>\r\n",
                      session.run(b"\x1b[C" * 6))

    def test_editor_displays_and_edits_utf8_letters(self):
        session = self.editor_terminal()
        word = "żółw".encode()
        # Two Lefts cross "w" and "ł"; Backspace deletes the two-byte "ó".
        result = session.run(b"printf '<%s>\\n' " + word + b"\x1b[D\x1b[D\x7f")
        self.assertIn("żółw".encode(), result)
        self.assertNotIn(b"\\xc5", result)
        self.assertIn("\r\n<żłw>\r\n".encode(), result)
        # Delete removes a whole letter too.
        self.assertIn("\r\n<ąę>\r\n".encode(),
                      session.run("printf '<%s>\\n' ąćę\x1b[D\x1b[D\x1b[3~".encode()))
        # Invisible or terminal-controlling code points stay escaped: a bidi
        # override, a zero-width space, the C1 CSI control, an overlong "ż",
        # a soft hyphen and a Cyrillic combining mark.
        for raw, shown in ((b"\xe2\x80\xae", b"\\xe2\\x80\\xae"),
                           (b"\xe2\x80\x8b", b"\\xe2\\x80\\x8b"),
                           (b"\xc2\x9b", b"\\xc2\\x9b"),
                           (b"\xe0\x85\xbc", b"\\xe0\\x85\\xbc"),
                           (b"\xc2\xad", b"\\xc2\\xad"),
                           (b"\xd2\x83", b"\\xd2\\x83")):
            with self.subTest(raw=raw):
                result = session.run(b": " + raw)
                self.assertIn(shown, result)
                self.assertNotIn(raw, result)

    def test_editor_refreshes_after_interrupted_utf8_input(self):
        prefix = b"printf '<%s>\\n' "
        session = self.editor_terminal()
        session.run(prefix + b"old")
        session.send(prefix)
        session.read_until(b"\x1b[2mold\x1b[0m")
        # Right must not accept the suggestion drawn for the previous draft.
        result = session.run(b"\xc5\x1b[C")
        self.assertIn(b"\\xc5", result)
        self.assertIn(b"\r\n<\xc5>\r\n", result)

        config = self.work / ".slopsh.conf"
        config.write_bytes(b"highlight = off\nsuggestions = off\n")
        config.chmod(0o600)
        plain = self.editor_terminal(HOME=str(self.work))
        result = plain.run(prefix + b"\xc5x")
        self.assertIn(b"\\xc5x\r\n", result)
        self.assertIn(b"\r\n<\xc5x>\r\n", result)

    def test_editor_joining_utf8_bytes_keeps_cursor_between_glyphs(self):
        session = self.editor_terminal()
        # Delete removes the ASCII byte between the two malformed bytes.
        # Backspace should then remove the complete, newly joined letter.
        result = session.run(b"printf '<%s>\\n' '\xc5x\xbc'" +
                             b"\x1b[D" * 3 + b"\x1b[3~\x7f")
        self.assertIn(b"\r\n<>\r\n", result)

    def test_editor_configuration_disables_highlighting_and_suggestions(self):
        config = self.work / ".slopsh.conf"
        config.write_bytes(b"# turn off decorations\r\nhighlight = on\r\n"
                           b"\thighlight = off # last value wins\r\nsuggestions = off")
        config.chmod(0o644)
        session = self.editor_terminal(HOME=str(self.work))
        prefix = b"printf '<%s>\\n'"
        session.run(prefix + b" old")
        result = session.run(prefix + b" \x1b[C")
        self.assertNotIn(b"\x1b[33m", result)
        self.assertNotIn(b"\x1b[2m", result)
        self.assertIn(b"\r\n<>\r\n", result)

    def test_editor_ignores_invalid_and_untrusted_configuration(self):
        config = self.work / ".slopsh.conf"
        env = dict(self.env, HOME=str(self.work), TERM="xterm")
        for content, mode, warning in (
            (b"highlight = off\nunknown = on\n", 0o600, b":2: invalid setting"),
            (b"highlight = off\0", 0o600, b"too large or contains NUL"),
            (b"#" * 4097, 0o600, b"too large or contains NUL"),
            (b"highlight = off\n", 0o666, b"ignored: not a singly linked regular file"),
        ):
            with self.subTest(content=content[:40], mode=mode):
                config.write_bytes(content)
                config.chmod(mode)
                terminal = Terminal(self, env, self.work)
                self.addCleanup(terminal.close)
                self.assertIn(warning, terminal.read_until(b"slopsh$ "))
                self.assertIn(b"\x1b[33m'quoted'\x1b[0m",
                              terminal.run(b"printf '%s\\n' 'quoted'"))
        config.unlink()
        target = self.work / "other.conf"
        target.write_bytes(b"highlight = off\n")
        target.chmod(0o600)
        config.symlink_to(target)
        terminal = Terminal(self, env, self.work)
        self.addCleanup(terminal.close)
        self.assertIn(b"ignored: not a singly linked regular file",
                      terminal.read_until(b"slopsh$ "))
        self.assertIn(b"\x1b[33m'linked'\x1b[0m",
                      terminal.run(b"printf '%s\\n' 'linked'"))

    def test_editor_configuration_does_not_change_scripts_or_dumb_terminal(self):
        config = self.work / ".slopsh.conf"
        env = dict(self.env, HOME=str(self.work), TERM="xterm")
        source = b"printf 'script\\n'; printf 'diagnostic\\n' >&2; exit 23\n"
        script = self.work / "sample"
        script.write_bytes(source)
        cases = [(("-c", source), b""), ((script,), b""), ((), source)]
        for args, data in cases:
            baseline = self.run_shell(*args, data=data, env=env)
            self.assertEqual((baseline.stdout, baseline.stderr, baseline.returncode),
                             (b"script\n", b"diagnostic\n", 23))
        config.write_bytes(b"highlight = off\nsuggestions = off\n")
        config.chmod(0o600)
        for args, data in cases:
            actual = self.run_shell(*args, data=data, env=env)
            self.assertEqual((actual.stdout, actual.stderr, actual.returncode),
                             (b"script\n", b"diagnostic\n", 23))
        # Shell-looking configuration lines are data, and dumb terminals do
        # not even load the file or print its syntax diagnostic.
        config.write_bytes(b"exit 71\n")
        terminal = Terminal(self, dict(env, TERM="dumb"), self.work)
        self.addCleanup(terminal.close)
        self.assertEqual(terminal.read_until(b"slopsh$ "), b"slopsh$ ")
        self.assertEqual(terminal.run(b"printf '<%s>\\n' dumb"),
                         b"printf '<%s>\\n' dumb\r\n<dumb>\r\nslopsh$ ")

    def prompt_terminal(self, config, columns=0, cwd=None, **variables):
        path = self.work / ".slopsh.conf"
        path.write_text(config)
        path.chmod(0o600)
        env = dict(self.env, HOME=str(self.work), TERM="xterm", **variables)
        terminal = Terminal(self, env, cwd or self.work, columns)
        self.addCleanup(terminal.close)
        return terminal

    def sleep_a_second(self, session, left=b""):
        """Runs `sleep 1`: the duration, after the prompt `left`, is 1.0s, or on a busy machine
        more, but no more than the time that passed here."""
        started = time.monotonic()
        session.send(b"slopbox sleep 1\n")
        output = session.read_prompt()
        elapsed = time.monotonic() - started
        shown = re.search(re.escape(left) + rb"(\d+\.\d)s$", visible(output))
        self.assertTrue(shown, output)
        self.assertGreaterEqual(float(shown[1]), 1.0, output)
        self.assertLessEqual(float(shown[1]), elapsed, output)
        return output

    def test_read_prompt_of_a_late_shell(self):
        late = self.work / "late"
        late.write_text(f"#!{sys.executable}\nimport os, time\ntime.sleep(0.5)\n"
                        f"os.execv({str(SHELL)!r}, ['slopsh'])\n")
        late.chmod(0o755)
        session = Terminal(self, self.env, self.work, shell=late)
        self.addCleanup(session.close)
        session.shell = SHELL.resolve()
        self.assertEqual(session.read_prompt(), b"slopsh$ ")
        # Not at a prompt while a command runs, and never without a limit.
        session.send(b"cat\n")
        with self.assertRaisesRegex(AssertionError, r"waiting for a prompt: b'cat\\r\\n'"):
            session.read_prompt(timeout=0.3)
        session.send(b"\x04")
        self.assertEqual(session.read_prompt(), b"cat\r\nslopsh$ ")

    def test_prompt_configuration_status_and_duration(self):
        mark = "#" if os.geteuid() == 0 else "$"
        user = pwd.getpwuid(os.getuid()).pw_name
        left = f"{user}@~ {mark} ".encode()
        session = self.prompt_terminal(
            'prompt = "{user}@{cwd} {mark} "\n'
            'prompt_right = "{status} {duration}"\n'
            'prompt_duration_min_ms = 1000\n'
            'prompt_colors = off\n'
            'highlight = off\nsuggestions = off\n')
        self.assertEqual(visible(session.read_prompt()), left)

        session.send(b"false\n")
        output = visible(session.read_prompt())
        self.assertTrue(output.endswith(left + b"1"), output)

        session.send(b"true\n")
        output = visible(session.read_prompt())
        self.assertTrue(output.endswith(left), output)

        self.sleep_a_second(session, left)

    def test_prompt_colours_and_auto_disabled(self):
        mark = "#" if os.geteuid() == 0 else "$"
        user = pwd.getpwuid(os.getuid()).pw_name
        config = ('prompt = "{user}@{cwd} {mark} "\n'
                  'prompt_right = "{duration}"\n'
                  'prompt_duration_min_ms = 1000\n'
                  'prompt_colors = auto\n'
                  'highlight = off\nsuggestions = off\n')
        session = self.prompt_terminal(config)
        output = session.read_prompt()
        self.assertIn(b"\x1b[1m", output)
        self.assertIn(b"\x1b[34m", output)
        self.assertIn(b"\x1b[33m", self.sleep_a_second(session))

        plain = self.prompt_terminal(config, NO_COLOR="1")
        output = plain.read_prompt()
        self.assertNotIn(b"\x1b[1m", output)
        self.assertNotIn(b"\x1b[34m", output)
        left = f"{user}@~ {mark} ".encode()
        self.assertTrue(visible(output).endswith(left), output)

    def test_prompt_status_always_and_never(self):
        mark = "#" if os.geteuid() == 0 else "$"
        common = ('prompt = "{mark} "\n'
                  'prompt_right = "{status} {duration}"\n'
                  'prompt_duration = off\n'
                  'prompt_colors = off\n'
                  'highlight = off\nsuggestions = off\n')
        always = self.prompt_terminal(common + 'prompt_status = always\n')
        output = visible(always.read_prompt())
        self.assertTrue(output.endswith(f"{mark} 0".encode()), output)
        always.send(b"true\n")
        output = visible(always.read_prompt())
        self.assertTrue(output.endswith(f"{mark} 0".encode()), output)

        never = self.prompt_terminal(common + 'prompt_status = never\n')
        never.read_prompt()
        never.send(b"false\n")
        output = visible(never.read_prompt())
        self.assertTrue(output.endswith(f"{mark} ".encode()), output)

    def test_prompt_configuration_is_validated(self):
        env = dict(self.env, HOME=str(self.work), TERM="xterm")
        cases = (b'prompt = "{bogus}"\n', b'prompt = "unterminated\n',
                 b'prompt_duration_min_ms = -1\n', b'prompt_status = sometimes\n',
                 b'prompt = "{status}\x1b[31m"\n')
        for content in cases:
            with self.subTest(content=content):
                path = self.work / ".slopsh.conf"
                path.write_bytes(content)
                path.chmod(0o600)
                terminal = Terminal(self, env, self.work)
                self.addCleanup(terminal.close)
                output = terminal.read_prompt()
                self.assertIn(b":1: invalid setting", output)
                self.assertTrue(visible(output).endswith(b"slopsh$ "), output)

    def test_right_prompt_hidden_on_a_narrow_terminal(self):
        mark = "#" if os.geteuid() == 0 else "$"
        session = self.prompt_terminal(
            'prompt = "{mark} "\n'
            'prompt_right = "{status} {duration}"\n'
            'prompt_status = always\n'
            'prompt_duration_min_ms = 0\n'
            'prompt_colors = off\n'
            'highlight = off\nsuggestions = off\n', columns=14)
        session.read_prompt()
        session.send(b"false\n")
        output = visible(session.read_prompt())
        self.assertTrue(output.endswith(f"{mark} ".encode()), output)
        self.assertNotIn(b"1 0ms", output)

    def test_prompt_quoted_comment_and_utf8_directory(self):
        nested = self.work / "żółć"
        nested.mkdir()
        session = self.prompt_terminal('prompt = "{cwd} # "\n', cwd=nested)
        output = visible(session.read_prompt())
        self.assertTrue(output.endswith("~/żółć # ".encode()), output)

    def test_prompt_on_tiny_terminal(self):
        for columns in (1, 11, 12):
            with self.subTest(columns=columns):
                session = self.prompt_terminal(
                    'prompt = "{mark} "\nprompt_right = "{status}"\n'
                    'prompt_status = always\nprompt_colors = off\n'
                    'highlight = off\nsuggestions = off\n', columns=columns)
                self.assertEqual(session.read_prompt(), b"")
                session.send(b"printf tiny\n")
                output = session.read_prompt()
                self.assertIn(b"tiny", output)
                self.assertNotIn(b"\x1b[", output)

    def test_prompt_quoted_escapes(self):
        mark = "#" if os.geteuid() == 0 else "$"
        session = self.prompt_terminal('prompt = "a\\\\b \\"q\\" {mark} "\n')
        output = visible(session.read_prompt())
        self.assertTrue(output.endswith(f'a\\b "q" {mark} '.encode()), output)

    def test_prompt_long_directory_keeps_its_tail(self):
        nested = self.work
        for number in range(20):
            nested = nested / f"directory-{number:02d}"
            nested.mkdir()
        session = self.prompt_terminal(
            'prompt = "{cwd} {mark} "\nprompt_colors = off\n'
            'highlight = off\nsuggestions = off\n', cwd=nested)
        output = visible(session.read_prompt())
        self.assertIn(b"...", output)
        self.assertIn(b"directory-19", output)

    def test_shipped_root_prompt_example(self):
        mark = "#" if os.geteuid() == 0 else "$"
        example = (ROOT / "config/slop/slopsh-root.conf").read_text()
        session = self.prompt_terminal(example)
        user = pwd.getpwuid(os.getuid()).pw_name
        output = visible(session.read_prompt())
        self.assertTrue(output.endswith(f"{user}@~ {mark} ".encode()), output)
        session.send(b"false\n")
        output = visible(session.read_prompt())
        self.assertTrue(output.endswith(f"{user}@~ {mark} 1".encode()), output)

    def test_long_prompt_respects_terminal_geometry(self):
        nested = self.work
        for number in range(20):
            nested = nested / f"żółć-directory-{number:02d}"
            nested.mkdir()
        for columns in (20, 80, 240):
            for template in ('{cwd} {mark} ', '{blue}' + 'ż' * 200 + '{reset} '):
                with self.subTest(columns=columns, template=template):
                    session = self.prompt_terminal(
                        f'prompt = "{template}"\nprompt_colors = on\n'
                        'highlight = off\nsuggestions = off\n',
                        columns=columns, cwd=nested)
                    initial = session.read_prompt()
                    left = visible(initial).decode()
                    # Every glyph here is a supported one-cell UTF-8 letter.
                    # Leave 11 editing cells plus the unused final column.
                    self.assertLessEqual(len(left), columns - 12, initial)
                    self.assertNotIn(b"\r", initial)
                    self.assertNotIn(b"\n", initial)
                    if '{cwd}' in template:
                        self.assertIn(b"...", initial)
                    session.send(b"abc\x1b[DZ")
                    edited = session.read_prompt()
                    positions = [int(value) for value in
                                 re.findall(rb"\x1b\[([0-9]+)G", edited)]
                    self.assertTrue(positions, edited)
                    self.assertTrue(all(1 <= col <= columns for col in positions), edited)
                    self.assertEqual(positions[-1], len(left) + 4, edited)
                    # Read the actual edited value back, including a long row
                    # that must scroll within the terminal rather than wrap.
                    session.send(b"\x01printf '<%s>\\n' \x05" + b"x" * (columns + 10))
                    scrolling = session.read_prompt()
                    positions = [int(value) for value in
                                 re.findall(rb"\x1b\[([0-9]+)G", scrolling)]
                    self.assertTrue(all(1 <= col <= columns for col in positions), scrolling)
                    session.send(b"\n")
                    result = session.read_prompt()
                    self.assertIn(b"\r\n<abZc" + b"x" * (columns + 10) + b">\r\n", result)

    def test_editor_dumb_and_nonterminal_have_no_escapes(self):
        env = dict(self.env, TERM="dumb", HOME=str(self.work))
        terminal = Terminal(self, env, self.work)
        self.addCleanup(terminal.close)
        self.assertEqual(terminal.read_until(b"slopsh$ "), b"slopsh$ ")
        self.assertEqual(terminal.run(b"printf '<%s>\\n' dumb"),
                         b"printf '<%s>\\n' dumb\r\n<dumb>\r\nslopsh$ ")
        result = self.run_shell(data=b"printf '<%s>\\n' pipe\n",
                                env=dict(env, TERM="xterm"))
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"<pipe>\n", b""))
        self.assertFalse((self.work / ".slopsh_history").exists())

    def test_words_quotes_and_utf8(self):
        self.command(r"""printf '<%s>\n' a" b"' c' "" '' d\ e 'żółć' "a\z" \"x\" """,
                     output='<a b c>\n<>\n<>\n<d e>\n<żółć>\n<a\\z>\n<"x">\n'.encode())

    def test_comment_and_semicolon_boundaries(self):
        self.command(" # nothing\nprintf '%s' a#b ';'; printf '%s' c; # last\n\n",
                     output=b"a#b;c")

    def test_expansion_preserves_arguments_and_does_not_reparse(self):
        self.command(r"""word='x y; exit 99 |'; printf '<%s>\n' $word "$word" "$missing" '$word' "\$word" """,
                     output=b"<x y; exit 99 |>\n<x y; exit 99 |>\n<>\n<$word>\n<$word>\n")

    def test_positional_and_special_parameters(self):
        result = self.command(
            """printf '%s\\n' "$0" "$#" "$1" "$10" "${10}" "${77}" "$$"; exit 42""",
            "named shell", "first word", *map(str, range(2, 11)), status=42)
        self.assertRegex(result.stdout, rb"\Anamed shell\n10\nfirst word\nfirst word0\n10\n\n[1-9][0-9]*\n\Z")

    def test_assignment_order_and_environment(self):
        result = self.command(
            """local=secret alias="$local"; INHERITED=updated
printf '%s\\n' "$alias"; env
export local EXPLICIT="two words"; unset INHERITED alias; env
printf '<%s>' "${alias}" """)
        first, second = result.stdout.split(b"local=secret\n")
        self.assertIn(b"secret\n", first)
        self.assertIn(b"INHERITED=updated\n", first)
        self.assertIn(b"EXPLICIT=two words\n", second)
        self.assertNotIn(b"alias=", result.stdout)
        self.assertEqual(result.stdout.count(b"INHERITED="), 1)
        self.assertTrue(result.stdout.endswith(b"<>"))

    def test_local_path_and_empty_path_component(self):
        self.command("""unset PATH; PATH=/missing::/other; printf '%s\\n' local; env""",
                     output=b"local\nINHERITED=parent\n")

    def test_path_search_continues_after_eacces(self):
        blocked = self.work / "blocked"
        blocked.mkdir()
        (blocked / "printf").touch(mode=0o600)
        self.command('PATH="blocked:$PATH"; printf "%s" reachable', output=b"reachable")
        self.command("PATH=blocked; printf x", status=126, diagnostic=b"printf:")

    def test_statuses(self):
        self.command("unknown-command; exit", status=127, diagnostic=b"unknown-command:")
        self.command("unknown-command; printf '%s' \"$?\"; :", output=b"127",
                     diagnostic=b"unknown-command:")
        self.command("slopbox unknown-command", status=2, diagnostic=b"unknown command")
        self.command("printf '%s' before; exit 79; printf ignored", status=79, output=b"before")
        self.command("exit 256", status=2, diagnostic=b"usage: exit")
        self.command('""', status=127, diagnostic=b"empty command name")
        self.command(":", output=b"")

    def test_logout_builtin(self):
        self.command("logout 17", status=17)
        self.command("printf before; logout 7; printf after", status=7,
                     output=b"before")
        self.command("logout 256", status=2, diagnostic=b"usage: logout")
        self.command("logout bad", status=2, diagnostic=b"usage: logout")

    def test_invalid_exit_stops_noninteractive_input(self):
        for invalid in ("300", "bad", "1 2", "''"):
            with self.subTest(invalid=invalid):
                self.command(f"exit {invalid}; printf unexpected\nprintf unexpected",
                             status=2, output=b"", diagnostic=b"usage: exit")

    def test_no_exec_format_fallback(self):
        script = self.work / "text"
        script.write_text("printf unexpected\n")
        script.chmod(0o700)
        self.command("./text", status=126, output=b"", diagnostic=b"./text:")

    def test_wait_reports_signal_status(self):
        child = self.work / "signal-child"
        child.write_text("#!/bin/sh\nkill -TERM \"$$\"\n")
        child.chmod(0o700)
        self.command("./signal-child", status=128 + signal.SIGTERM)

    def test_streams_and_stdin_read_ahead(self):
        file = self.work / "input file"
        file.write_bytes(b"input\0bytes\n")
        self.command('cat "input file"', output=b"input\0bytes\n")
        self.command("cat", data=b"from stdin\n", output=b"from stdin\n")
        result = self.run_shell(data=b"cat\nchild reads these bytes\n")
        self.assertEqual((result.returncode, result.stdout, result.stderr),
                         (0, b"child reads these bytes\n", b""))

    def test_script_file_version_and_arguments(self):
        script = self.work / "-file with spaces"
        script.write_text("#!/bin/slopsh\n# slopsh-version: 1\nprintf '%s' \"$0:$1\"")
        result = self.run_shell("--", script.name, "arg x")
        self.assertEqual((result.returncode, result.stdout, result.stderr),
                         (0, b"-file with spaces:arg x", b""))
        script.write_text("#!/bin/slopsh\n# slopsh-version: 9\nprintf unexpected")
        result = self.run_shell("--", script.name)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, b"")
        self.assertIn(b":2:1: unsupported slopsh language version", result.stderr)
        self.command("# slopsh-version: 1x\nprintf unexpected", status=2, output=b"",
                     diagnostic=b"unsupported slopsh language version")
        for marker in ("#slopsh-version: 2", "# slopsh-version 2",
                       "# slopsh-version: 2", "# Slopsh-version: 2"):
            with self.subTest(marker=marker):
                self.command(f"{marker}\nprintf unexpected", status=2, output=b"",
                             diagnostic=b"unsupported slopsh language version")
        self.command("#\tSLOPSH-VERSION 1\nprintf allowed", output=b"allowed")

    def test_script_file_is_closed_on_exec(self):
        script = self.work / "private-script"
        script.write_text(
            f"'{sys.executable}' -c 'import os, sys; "
            "want = os.path.abspath(sys.argv[1]); "
            "assert not any(os.path.realpath(\"/proc/self/fd/\" + fd) == want "
            "for fd in os.listdir(\"/proc/self/fd\"))' \"$0\"\n"
        )
        result = self.run_shell(script)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"", b""))

    def test_syntax_error_prevents_execution_of_that_line(self):
        for suffix in ("'unclosed", '"unclosed', "escape\\", "|", "|> cat", "x &;",
                       "> result |", "$((1 + 1)", "`printf x`", "${bad!x}",
                       "&&", "||", "$(printf x", "$(printf ')'", ") :", "x & & :",
                       "ok; if", "ok; printf y <>f", "ok;; :", "ok >",
                       "9>result <<HERE", "10>result"):
            with self.subTest(suffix=suffix):
                self.command(f"printf unexpected; printf {suffix}", status=2,
                             output=b"", diagnostic=b"slopsh: -c:1:")
        self.assertFalse((self.work / "result").exists())

    def test_builtin_usage_errors(self):
        self.command("export bad-name=1", status=2, diagnostic=b"invalid variable name")
        self.command("unset NAME=value", status=2, diagnostic=b"invalid variable name")
        self.command("export", status=2, diagnostic=b"usage: export")

    def test_limits_and_embedded_nul(self):
        self.command(":" + " " * 16383, output=b"")
        self.command(":" + " " * 16384, status=2, diagnostic=b"line too long")
        self.command(":" + " ''" * 255, output=b"")
        self.command(":" + " ''" * 256, status=2, diagnostic=b"too many words")
        result = self.run_shell("-c", ': "$LONG" "$LONG" "$LONG"',
                                env={**self.env, "LONG": "x" * 50000})
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"word expansion:", result.stderr)
        result = self.run_shell(data=b"printf unexpected\0\n")
        self.assertEqual((result.returncode, result.stdout), (2, b""))
        self.assertIn(b"NUL byte in input", result.stderr)

    def test_representative_posix_subset(self):
        # Expected results are written here, not taken from a host shell (criterion 4).
        scripts = [
            ("name='two words'; printf '[%s]\\n' \"${name}\"", 0, b"[two words]\n"),
            ("printf '%s\\n' \"${1}\" \"$#\"; exit 41", 41, b"one arg\n1\n"),
            ("printf '<%s>\\n' 'literal #;' a\\ b \"\\$1\"; :", 0,
             b"<literal #;>\n<a b>\n<$1>\n"),
            ("printf '%s' 'two words' | cat | wc -c", 0, b"9\n"),
            ("printf '%s' first >file; printf '%s' second >>file; cat <file", 0,
             b"firstsecond"),
        ]
        for text, status, output in scripts:
            with self.subTest(text=text):
                self.command(text, "script", "one arg", status=status, output=output)
        result = self.command("export INHERITED=\"new value\"; slopbox env; unset INHERITED")
        self.assertIn(b"INHERITED=new value\n", result.stdout)

    def test_generated_lexer_inputs(self):
        generator = random.Random(1)
        # No slashes or names of available commands; redirections are confined to scratch.
        alphabet = "aB09_ \t$?{}#'\"`\\<>|()&"
        with tempfile.TemporaryDirectory(prefix="parser-", dir=self.work) as scratch:
            for _ in range(120):
                sample = "".join(generator.choices(alphabet, k=generator.randrange(1, 200)))
                result = self.run_shell("-c", ": " + sample + "\n:", cwd=scratch)
                self.assertIn(result.returncode, (0, 1, 2), (sample, result))
                self.assertEqual(result.stdout, b"")

    def test_pipeline_streams_and_status(self):
        source = self.work / "large file"
        source.write_bytes(b"0123456789abcdef" * 32768)
        self.command('cat "large file" | cat | wc', output=b"0 1 524288\n")
        self.command("unknown-command | cat", status=0, output=b"",
                     diagnostic=b"unknown-command:")
        self.command(": | unknown-command", status=127, output=b"",
                     diagnostic=b"unknown-command:")
        self.command("exit 72 | exit 17; printf '%s' \"$?\"; : | exit 23",
                     status=23, output=b"17")
        self.command('x=parent; x=child | export x; printf "%s" "$x"', output=b"parent")

    def test_redirect_files_and_pipeline_precedence(self):
        self.command('''filename="with spaces"
printf 'before' >"$filename"; printf 'after' >>"$filename"
cat <"$filename" | cat
cat <"$filename" >copy | wc
cat copy''', output=b"beforeafter0 0 0\nbeforeafter")
        self.assertEqual((self.work / "copy").read_bytes(), b"beforeafter")
        self.command("cat 3<copy 0<&3", output=b"beforeafter")
        self.command("printf '%s' three 3>third >&3", output=b"")
        self.assertEqual((self.work / "third").read_bytes(), b"three")
        self.command("printf '<%s>' '2'>digits", output=b"")
        self.assertEqual((self.work / "digits").read_bytes(), b"<2>")
        self.command(">empty", output=b"")
        self.assertEqual((self.work / "empty").read_bytes(), b"")

    def test_descriptor_redirections_are_applied_in_order(self):
        self.command("slopbox no-such-command >combined 2>&1", status=2, output=b"")
        self.assertIn(b"unknown command", (self.work / "combined").read_bytes())
        result = self.command("slopbox no-such-command 2>&1 >separate", status=2)
        self.assertIn(b"unknown command", result.stdout)
        self.assertEqual((self.work / "separate").read_bytes(), b"")
        self.command("slopbox no-such-command 2>&-", status=2, output=b"")
        self.command("printf no 1>&0", status=1, output=b"", diagnostic=b"redirect fd 1")
        self.command("cat <missing", status=1, output=b"", diagnostic=b"redirect fd 0")
        self.command("printf no >&invalid", status=1, output=b"", diagnostic=b"redirect fd 1")

    def test_builtin_descriptors_are_restored_even_on_error(self):
        self.command('''export KEEP=ok 7>built 2>&7
NEVER=set 2>errors 8>&9
printf '<%s><%s>' "$KEEP" "$NEVER"
export bad-name=1''', status=2, output=b"<ok><>", diagnostic=b"invalid variable name")
        self.assertEqual((self.work / "built").read_bytes(), b"")
        self.assertIn(b"redirect fd 8", (self.work / "errors").read_bytes())
        self.command('''export bad-name=1 2>built
export also-invalid=2''', status=2, diagnostic=b"also-invalid: invalid variable name")
        self.assertIn(b"bad-name: invalid variable name", (self.work / "built").read_bytes())

    def test_bad_redirection_on_special_builtin_stops_noninteractive_input(self):
        for builtin in ("exit 3", "export X=1", "unset X", ":"):
            with self.subTest(builtin=builtin):
                self.command(f"{builtin} 2>missing/log; printf unexpected\nprintf unexpected",
                             status=1, output=b"", diagnostic=b"redirect fd 2")
        self.command("exit 3 2>missing/log | cat; printf recovered", output=b"recovered",
                     diagnostic=b"redirect fd 2")

    def test_script_close_error_names_the_script(self):
        script = self.work / "close-error.sl"
        script.write_text(":\n")
        result = self.run_shell(script.name, shell=FAULT_SHELL,
                                env={**self.env, "SLOPSH_TEST_CLOSE_ERROR": "1"})
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"close-error.sl: close:", result.stderr)

    def test_backup_close_error_does_not_end_the_shell(self):
        result = self.run_shell("-c", ': >output; printf "%s" "$?"',
                                shell=FAULT_SHELL,
                                env={**self.env, "SLOPSH_TEST_CLOSE_ERROR": "1"})
        self.assertEqual((result.returncode, result.stdout), (0, b"1"))
        self.assertIn(b"close", result.stderr)

    def test_standard_fd_restore_error_is_reported_to_original_stderr(self):
        result = self.run_shell("-c", ": 2>output; printf unexpected", shell=FAULT_SHELL,
                                env={**self.env, "SLOPSH_TEST_RESTORE_ERROR": "1"})
        self.assertEqual((result.returncode, result.stdout), (1, b""))
        self.assertIn(b"cannot restore standard fd 2; exiting", result.stderr)
        self.assertEqual((self.work / "output").read_bytes(), b"")

    def test_script_source_is_not_a_user_descriptor(self):
        script = self.work / "fd-script"
        script.write_text('cat <&3; printf "%s" "$?"\n')
        result = self.run_shell(script)
        self.assertEqual((result.returncode, result.stdout), (0, b"1"))
        self.assertIn(b"redirect fd 0", result.stderr)

    def test_pipeline_works_with_standard_descriptors_closed(self):
        for closed in (0, 1, 2):
            with self.subTest(closed=closed):
                result = subprocess.run(
                    [SHELL, "-c", "printf '%s' data | cat >result"],
                    env=self.env, cwd=self.work, timeout=5,
                    preexec_fn=lambda: os.close(closed),
                )
                self.assertEqual(result.returncode, 0)
                self.assertEqual((self.work / "result").read_bytes(), b"data")
                (self.work / "result").unlink()

    def test_pipeline_setup_failure_does_not_run_a_partial_pipeline(self):
        def limit_descriptors():
            resource.setrlimit(resource.RLIMIT_NOFILE, (7, 7))

        # 0–2 are the standard streams, 3–4 are the start pipe and 5–6 the
        # first data pipe. The second data pipe needs two more free slots.
        result = subprocess.run(
            [SHELL, "-c", ": >unexpected | cat | cat; exit $?"],
            cwd=self.work, env=self.env, input=b"", capture_output=True,
            preexec_fn=limit_descriptors, timeout=5,
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"slopsh: pipe:", result.stderr)
        self.assertFalse((self.work / "unexpected").exists())

    def test_prompt_and_recovery_on_a_pty(self):
        master, slave = os.openpty()
        try:
            with subprocess.Popen([SHELL], stdin=slave, stderr=slave, stdout=subprocess.PIPE,
                                  env=self.env, cwd=self.work) as child:
                try:
                    def read_prompt():
                        output = b""
                        deadline = time.monotonic() + 5
                        while b"slopsh$ " not in output:
                            remaining = max(0, deadline - time.monotonic())
                            self.assertTrue(select.select([master], [], [], remaining)[0],
                                            output)
                            try:
                                output += os.read(master, 4096)
                            except OSError as error:
                                if error.errno != errno.EIO:
                                    raise
                                self.fail(f"PTY closed before prompt: {output!r}")
                        return output

                    # The pty is not the shell's controlling terminal (D-030).
                    self.assertEqual(read_prompt(), NO_JOB_CONTROL + b"slopsh$ ")
                    os.write(master, b"printf ) x\n")
                    self.assertIn(b"unexpected ')'", read_prompt())
                    os.write(master, b"exit bad\n")
                    self.assertIn(b"usage: exit", read_prompt())
                    os.write(master, b"exit 3 2>missing/log\n")
                    self.assertIn(b"redirect fd 2", read_prompt())
                    os.write(master, b"printf '%s' recovered; exit 23\n")
                    self.assertEqual(child.communicate(timeout=5)[0], b"recovered")
                    self.assertEqual(child.returncode, 23)
                finally:
                    if child.poll() is None:
                        child.kill()
        finally:
            os.close(slave)
            os.close(master)

    # Stage 5 #4: globbing, command substitution, && and ||, multiline input.

    def make_files(self, directory, *names):
        root = self.work / directory
        for name in names:
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            if name.endswith("/"):
                path.mkdir(exist_ok=True)
            else:
                path.touch()
        return root

    def test_glob_wildcards_brackets_and_order(self):
        self.make_files("g", "a.c", "b.c", "B.c", "_.c", "ab.c", "x y.c", "!.c", "[a",
                        ".hidden.c", "d/e/f.c", "d/g.c", "d/h/")
        self.command("printf '<%s>' g/*.c", output=b"<g/!.c><g/B.c><g/_.c><g/a.c><g/ab.c><g/b.c><g/x y.c>")
        self.command("printf '<%s>' g/?.c", output=b"<g/!.c><g/B.c><g/_.c><g/a.c><g/b.c>")
        self.command("printf '<%s>' g/[ab].c g/[!ab].c g/[a-c].c",
                     output=b"<g/a.c><g/b.c><g/!.c><g/B.c><g/_.c><g/a.c><g/b.c>")
        self.command("printf '<%s>' g/[[:upper:]_].c g/[[:alpha:]][[:lower:]].c",
                     output=b"<g/B.c><g/_.c><g/ab.c>")
        self.command("""printf '<%s>' g/["!"a].c g/[a""", output=b"<g/!.c><g/a.c><g/[a>")
        self.command("printf '<%s>' g/*/*.c g/d/* g/*/", output=b"<g/d/g.c><g/d/e><g/d/g.c><g/d/h><g/d/>")
        self.command(f"printf '<%s>' {self.work}/g/a*.c",
                     output=f"<{self.work}/g/a.c><{self.work}/g/ab.c>".encode())

    def test_glob_hidden_names_and_dot_entries(self):
        self.make_files("g", "visible", ".hidden")
        self.command("printf '<%s>' g/* g/.* g/?hidden",
                     output=b"<g/visible><g/.hidden><g/?hidden>")

    def test_glob_only_unquoted_script_characters_are_patterns(self):
        self.make_files("g", "a.c", "b.c")
        self.command(r"""p='g/*.c'; printf '<%s>' "g/*.c" 'g/*.c' g/\*.c $p "$p" "$(printf 'g/*.c')" """,
                     output=b"<g/*.c><g/*.c><g/*.c><g/*.c><g/*.c><g/*.c>")
        self.command("x=g/*.c; printf '<%s>' \"$x\"; : >g/*.out; printf '<%s>' g/*.out",
                     output=b"<g/*.c><g/*.out>")
        self.assertTrue((self.work / "g" / "*.out").exists())

    def test_glob_without_a_match_keeps_the_word(self):
        self.make_files("g", "a.c")
        self.command("printf '<%s>' g/*.h g/missing/*.c g/[z] '' g/a.c/*",
                     output=b"<g/*.h><g/missing/*.c><g/[z]><><g/a.c/*>")

    def test_glob_deep_pattern_with_a_small_stack(self):
        # Regression (PR #24 review): one recursive call per path component
        # overflowed a 1 MiB stack for a ~2,000-component pattern.
        self.make_files("g", "d/")

        def small_stack():
            resource.setrlimit(resource.RLIMIT_STACK, (1 << 20, 1 << 20))

        pattern = "*/" + "a/" * 2040 + "*"
        result = subprocess.run([SHELL, "-c", f"printf '%s' {pattern}"], cwd=self.work,
                                env=self.env, capture_output=True, preexec_fn=small_stack,
                                timeout=5)
        self.assertEqual((result.returncode, result.stdout, result.stderr),
                         (0, pattern.encode(), b""))

    def test_glob_errors(self):
        root = self.make_files("many", *(f"{i:05}" for i in range(4097)))
        self.command("printf unexpected many/*; printf '%s' \"$?\"", output=b"1",
                     diagnostic=b"too many arguments")
        # 4,096 argv entries in all: the command name and 4,095 matches.
        (root / "04096").unlink()
        (root / "04095").unlink()
        self.command(": many/*; printf '%s' \"$?\"", output=b"0")
        with self.subTest("a pattern in an unreadable directory stays as written"):
            if os.geteuid() == 0:
                self.skipTest("running as root, a mode-0 directory is still readable")
            locked = self.make_files("g", "locked/x.c") / "locked"
            locked.chmod(0)
            self.addCleanup(locked.chmod, 0o700)
            self.command("printf '<%s>' g/locked/*.c", output=b"<g/locked/*.c>")

    def test_command_substitution(self):
        self.command("""printf '<%s>' "$(printf 'a\\n\\nb\\n\\n')" $(printf one) x$(printf '%s' 'y z')""",
                     output=b"<a\n\nb><one><xy z>")
        self.command("""printf '<%s>' "$(printf '%s' "$(printf ')')")" "$(
    printf first; printf ' '
    printf second # comment )
)" "$()" """, output=b"<)><first second><>")
        self.command("""printf '<%s>' "$(x=inner; printf '%s' "$x")" "$x" "$(cat)" """,
                     data=b"from stdin\n", output=b"<inner><><from stdin>")
        self.command("""printf %s "$(printf out; printf err >&2)" >"$(printf target)" """,
                     output=b"", diagnostic=b"err")
        self.assertEqual((self.work / "target").read_bytes(), b"out")

    def test_command_substitution_statuses(self):
        self.command("x=$(exit 3); printf '%s ' \"$?\"; x=$(exit 4) y=$(:); printf '%s ' \"$?\"; "
                     "printf '%s' \"$(exit 5)\"; printf '%s ' \"$?\"; >/dev/null x=$(exit 6); printf %s \"$?\"",
                     output=b"3 0 0 6")
        # One lexical word is one argument, so an empty `$(...)` is an empty command name.
        self.command("$(exit 6)", status=127, diagnostic=b"empty command name")
        self.command("printf '<%s>' \"$(unknown-command)\"", output=b"<>",
                     diagnostic=b"unknown-command:")
        self.command("printf '<%s>' \"$(exit 2; printf not-reached)\"", output=b"<>")
        # Regression (PR #24 review): an empty body kept the previous status.
        self.command("cat missing; x=$(); printf %s \"$?\"", output=b"0", diagnostic=b"missing")
        self.command("cat missing; x=$(  # only a comment\n); printf %s \"$?\"", output=b"0",
                     diagnostic=b"missing")
        self.command("cat missing; printf %s \"$(printf '%s' \"$?\")\"", output=b"1",
                     diagnostic=b"missing")

    def test_command_substitution_errors(self):
        (self.work / "nul").write_bytes(b"a\0b")
        self.command('printf unexpected "$(cat nul)"; printf "%s" "$?"', output=b"1",
                     diagnostic=b"command substitution: output contains a NUL byte")
        (self.work / "big").write_bytes(b"x" * (SH_ARGUMENT_BYTES + 1))
        self.command('printf unexpected "$(cat big)"; printf "%s" "$?"', output=b"1",
                     diagnostic=b"command substitution: Argument list too long")
        nested = "printf deep"
        for depth in range(1, 18):
            nested = f"printf '%s' \"$({nested})\""
            if depth == 16:
                self.command(nested, output=b"deep")
        self.command(nested, status=2,
                     output=b"", diagnostic=b"nested too deeply")
        for text in ("printf unexpected; $(printf x |)", "printf unexpected; $(if)",
                     "printf unexpected; $((1)", "printf unexpected; `printf x`",
                     "printf unexpected; $(printf x"):
            with self.subTest(text=text):
                self.command(text, status=2, output=b"", diagnostic=b"slopsh: -c:1:")

    def test_and_or_lists(self):
        self.command("cat missing && printf no || printf yes; : && printf a && printf b; : || printf no",
                     output=b"yesab", diagnostic=b"missing")
        # Equal precedence, left to right: `: || x && y` runs y.
        self.command(": || printf x && printf y; cat missing || cat missing || printf z",
                     output=b"yz", diagnostic=b"missing")
        self.command("printf ab | wc && printf ok", output=b"0 1 2\nok")
        self.command("cat missing &&\n\n  printf no ||  # comment\n  printf '%s' \"$?\"",
                     output=b"1", diagnostic=b"missing")
        self.command(": && exit 7 || printf no; printf no", status=7, output=b"")
        self.command("cat missing && printf no; printf '%s' \"$?\"", output=b"1",
                     diagnostic=b"missing")
        for text in ("&& printf x", "printf a && && printf b", "printf a || ; printf b",
                     "& printf a", "printf a & ; printf b", "printf a &&", "printf a ||\n"):
            with self.subTest(text=text):
                self.command(text, status=2, output=b"", diagnostic=b"slopsh: -c:")

    def test_multiline_input(self):
        self.command("printf '<%s>' 'one\ntwo' \"three\nfour\" fi\\\nve \\\n six '\\\n'",
                     output=b"<one\ntwo><three\nfour><five><six><\\\n>")
        self.command('printf "<%s>" "a\\\nb"', output=b"<ab>")
        self.command("printf '%s' piped |\n  # comment\n\n  cat", output=b"piped")
        script = self.work / "multi.sl"
        script.write_text("printf first\nprintf '%s' 'second\n\nline'\nprintf a |\n  cat )\nprintf unreached\n")
        result = self.run_shell(script.name)
        self.assertEqual((result.returncode, result.stdout), (2, b"firstsecond\n\nline"))
        self.assertEqual(result.stderr, b"slopsh: multi.sl:6:7: unexpected ')'\n")
        script.write_text("printf first\nprintf 'never closed\n:\n")
        result = self.run_shell(script.name)
        self.assertEqual((result.returncode, result.stdout), (2, b"first"))
        self.assertEqual(result.stderr, b"slopsh: multi.sl:2:8: unclosed quote\n")
        script.write_text("printf first\nprintf '<%s>' x$(\n printf a\n")
        result = self.run_shell(script.name)
        self.assertEqual((result.returncode, result.stdout), (2, b"first"))
        self.assertEqual(result.stderr,
                         b"slopsh: multi.sl:2:16: unclosed command substitution\n")

    def test_multiline_command_limit(self):
        line = "x" * 16000
        self.command("printf unexpected '" + "\n".join([line] * 5) + "'", status=2,
                     output=b"", diagnostic=b"-c:5:1: command too long")
        self.command("printf '%s' '" + "\n".join([line] * 4) + "' | wc",
                     output=b"3 4 64003\n")

    def test_continuation_prompt_on_a_pty(self):
        master, slave = os.openpty()
        try:
            with subprocess.Popen([SHELL], stdin=slave, stderr=slave, stdout=subprocess.PIPE,
                                  env=self.env, cwd=self.work) as child:
                try:
                    def read_until(marker):
                        output = b""
                        deadline = time.monotonic() + 5
                        while not output.endswith(marker):
                            remaining = max(0, deadline - time.monotonic())
                            self.assertTrue(select.select([master], [], [], remaining)[0],
                                            output)
                            output += os.read(master, 4096)
                        return output

                    read_until(b"slopsh$ ")
                    os.write(master, b"printf '%s' 'a\n")
                    read_until(b"> ")
                    os.write(master, b"b' &&\n")
                    read_until(b"> ")
                    os.write(master, b"printf ' done'\n")
                    read_until(b"slopsh$ ")
                    os.write(master, b"exit\n")
                    self.assertEqual(child.communicate(timeout=5)[0], b"a\nb done")
                    self.assertEqual(child.returncode, 0)
                finally:
                    if child.poll() is None:
                        child.kill()
        finally:
            os.close(slave)
            os.close(master)


    # Stage 5 #5: compound commands, functions, cd and here-documents.
    # slopbox has no true/false; these functions stand in for them.
    BOOLS = "true() { :; }; false() { ! :; }\n"

    def script(self, text, *args, **kwargs):
        return self.command(self.BOOLS + text, *args, **kwargs)

    def test_if_elif_else(self):
        self.script("if true; then printf a; fi; if false; then printf no; elif false\n"
                    "then printf no\nelif true; then printf b; else printf no; fi\n"
                    "if false; then :; else printf c; fi", output=b"abc")
        self.script("if false; then :; fi; printf %s \"$?\"; "
                    "if true; then cat missing; fi; printf %s \"$?\"; "
                    "if cat missing; then :; fi >/dev/null 2>&1; printf %s \"$?\"",
                    output=b"010", diagnostic=b"missing")
        for text in ("if true; then printf a", "if; then :; fi", "if true; fi",
                     "printf no; then :", "fi", "if true; then; fi", "if true then :; fi"):
            with self.subTest(text=text):
                self.script(text, status=2, output=b"", diagnostic=b"slopsh: -c:")

    def test_while_until_break_continue(self):
        self.script("""i=
while case $i in xxx) false;; *) true;; esac; do i=x$i; printf %s "$i"; done
printf ' %s ' "$?"
until true; do printf no; done; printf %s "$?"
""", output=b"xxxxxx 0 0")
        self.script("""for a in 1 2 3; do
  for b in x y z; do
    case $b in y) continue;; esac
    case $a$b in 2x) continue 2;; 3z) break 2;; esac
    printf '%s%s ' "$a" "$b"
  done
done; printf %s "$?"
while true; do while true; do break 2; done; printf no; done; printf ' ok'""",
                    output=b"1x 1z 3x 0 ok")
        self.command("break; printf '%s' \"$?\"", output=b"1", diagnostic=b"not in a loop")
        for text in ("while true; do :", "while true; done", "until; do :; done",
                     "while true; do; done"):
            with self.subTest(text=text):
                self.script(text, status=2, output=b"", diagnostic=b"slopsh: -c:")

    def test_while_break_status(self):
        # `break 0` is a usage error; the loop keeps running, so cap it.
        self.script("for i in a; do break 0; done; printf %s \"$?\"", output=b"2",
                    diagnostic=b"usage: break")

    def test_for_loops(self):
        self.make_files("g", "a.c", "b.c")
        self.command("""for word in one "two words" g/*.c; do printf '<%s>' "$word"; done
for none in; do printf no; done; printf ' %s %s' "$?" "$word"
for arg; do printf '[%s]' "$arg"; done
for arg
do printf '(%s)' "$arg"; done""", "script", "p1", "p 2",
                     output=b"<one><two words><g/a.c><g/b.c> 0 g/b.c[p1][p 2](p1)(p 2)")
        for text in ("for 1x in a; do :; done", "for x in a b do :; done",
                     "for x in a; :; done", "for; do :; done", "for x=1 in a; do :; done"):
            with self.subTest(text=text):
                self.command(text, status=2, output=b"", diagnostic=b"slopsh: -c:")

    def test_case(self):
        self.make_files("g", "a.c")
        self.command("""for value in apple b.c '*' Q ''; do
  case $value in
    a*|z) printf 'a-word ' ;;
    (*.c) printf 'c-file ' ;;
    "*") printf 'star ' ;;
    [[:upper:]]) printf 'upper '
    ;;
    '') ;;
  esac
done; printf '%s' "$?"
pattern='*'; case x in $pattern) printf no;; "$pattern") printf no;; esac; printf ' %s' "$?"
case g/*.c in g/a.c) printf no;; g/\\*.c) printf ' literal';; esac""",
                     output=b"a-word c-file star upper 0 0 literal")
        for text in ("case x in x) :", "case x in x :; esac", "case x x) :; esac",
                     "case in x) :; esac", "case x in x) :;; y) :; z) :; esac"):
            with self.subTest(text=text):
                self.command(text, status=2, output=b"", diagnostic=b"slopsh: -c:")

    def test_functions(self):
        self.command("""show() {
  printf '%s|%s|%s|%s\\n' "$0" "$#" "$1" "$2"
  return 7
}
show "a b" c; printf '%s\\n' "$?"; printf '%s|%s\\n' "$#" "$1"
fact() { case $1 in xxxx) printf done;; *) fact "x$1";; esac; }; fact ""
printf '\\n'
last() { cat missing 2>/dev/null; return; }; last; printf '%s\\n' "$?"
printf() { slopbox printf "<%s>" "$1"; }; printf shadowed
""", "name", "outer", output=b"name|2|a b|c\n7\n1|outer\ndone\n1\n<shadowed>")

    def test_function_definitions_and_scope(self):
        self.command("""redefine() { redefine() { slopbox printf second; }; slopbox printf first; }
redefine; redefine; slopbox printf ' '
out() { slopbox printf "$1"; } >fn-out; out a; out b; slopbox cat fn-out
slopbox printf ' '; slopbox printf x | { slopbox cat; slopbox printf y; }""",
                     output=b"firstsecond b xy")
        self.command("exit() { :; }", status=1, diagnostic=b"special builtin cannot be redefined")
        self.command("f() printf x", status=2, diagnostic=b"must be a compound command")
        self.command("f( ) { :; }; f; f (", status=2, diagnostic=b"slopsh: -c:")
        self.command("deep() { deep; }; deep; printf '%s' \"$?\"", output=b"1",
                     diagnostic=b"nested too deeply")

    def test_local_and_return(self):
        self.command("""value=global; export EXPORTED=outer
inner() { printf '%s %s|' "$value" "$EXPORTED"; value=changed-by-inner; }
outer() {
  local value=local EXPORTED
  printf '%s [%s]|' "$value" "$EXPORTED"; inner; slopbox env | slopbox grep -c EXPORTED=
  local value; printf '<%s>|' "$value"
}
outer; printf '%s %s|' "$value" "$EXPORTED"; slopbox env | slopbox grep EXPORTED=
""", output=b"local []|local |0\n<changed-by-inner>|global outer|EXPORTED=outer\n")
        self.command("local x=1", status=2, diagnostic=b"not in a function")
        self.command("return 3; printf '%s' \"$?\"", output=b"1", diagnostic=b"not in a function")
        self.command("f() { local 1x; }; f", status=2, diagnostic=b"invalid variable name")
        self.command("f() { return 256; }; f", status=2, diagnostic=b"usage: return")

    def test_subshells_and_groups(self):
        self.command("""x=outer; (x=inner; cd /; printf '%s %s|' "$x" "$PWD"; exit 4; printf no)
printf '%s %s|' "$?" "$x"
{ x=group; printf '%s|' "$x"; } >grouped; slopbox cat grouped; printf '%s|' "$x"
(printf sub) | slopbox cat; ( (exit 3) ); printf '|%s' "$?" """,
                     output=b"inner /|4 outer|group|group|sub|3")
        self.assertNotEqual(Path(self.work), Path("/"))
        for text in ("()", "( :", "{ :; }}", "{ }", "{ printf x }", "( : ) x"):
            with self.subTest(text=text):
                self.command(text, status=2, output=b"", diagnostic=b"slopsh: -c:")

    def test_negation(self):
        self.command("! cat missing 2>/dev/null; printf %s \"$?\"; ! :; printf %s \"$?\"; "
                     "! printf a | cat missing 2>/dev/null; printf %s \"$?\"", output=b"010")
        self.command("! ! :", status=2, diagnostic=b"slopsh: -c:")

    def test_cd(self):
        sub = self.make_files("g", "sub/") / "sub"
        env = {**self.env, "HOME": str(sub), "PWD": str(self.work)}
        result = self.run_shell("-c", """cd g/sub; printf '%s|%s|' "$PWD" "$OLDPWD"
cd ..; cd -; cd; printf '%s|' "$PWD"; slopbox env""", env=env)
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        output = result.stdout.decode()
        self.assertTrue(output.startswith(f"{sub}|{self.work}|{sub}\n{sub}|"), output)
        self.assertIn(f"\nPWD={sub}\n", "\n" + output)
        result = self.run_shell("-c", "cd g; cd sub; printf '%s' \"$OLDPWD\"", env=env)
        self.assertEqual(result.stdout, f"{self.work}/g".encode())
        result = self.run_shell("-c", "cd missing; printf '%s' \"$?\"; cd a b; printf '%s' \"$?\"; "
                                "unset HOME; cd; printf '%s' \"$?\"; cd -; printf '%s' \"$?\"",
                                env={k: v for k, v in env.items() if k != "OLDPWD"})
        self.assertEqual((result.returncode, result.stdout), (0, b"1211"))
        for message in (b"cd: missing:", b"usage: cd", b"HOME is not set", b"OLDPWD is not set"):
            self.assertIn(message, result.stderr)

    def test_here_documents(self):
        self.command("""name=world
slopbox cat <<END; slopbox cat <<'RAW' 3<<-TABS
hello $name $(printf sub) \\$name \\\\ \\x 'q' "d"
line \\
joined
END
raw $name \\
RAW
	tabbed $name
	TABS
cat 3<<X 0<&3
three
X
show() { slopbox cat; }; show <<EOF
$name in function
EOF
{ slopbox cat; } <<EOF
group
EOF""", output=b"hello world sub $name \\ \\x 'q' \"d\"\nline joined\nraw $name \\\nthree\n"
                     b"world in function\ngroup\n")
        self.command("f() { slopbox cat <<EOF\n$1\nEOF\n}; f one; f two", output=b"one\ntwo\n")
        big = "x" * 1000 + "\n"
        self.command(": <<EOF\n" + big * 60 + "EOF\nprintf ok", output=b"ok")
        self.command("slopbox wc <<EOF\n" + big * 60 + "EOF", output=b"60 60 60060\n")

    def test_here_document_errors(self):
        for text in ("printf no; cat <<EOF\nbody", "printf no; cat <<EOF",
                     "printf no; cat <<EOF\n`printf x`\nEOF",
                     "printf no; cat <<EOF\n$(printf x\nEOF", "printf no; cat <<\nEOF"):
            with self.subTest(text=text):
                self.command(text, status=2, output=b"", diagnostic=b"slopsh: -c:")
        self.command("cat <<EOF\nbody\nEOF more", status=2, output=b"",
                     diagnostic=b"unterminated here-document")

    def test_here_document_without_a_free_descriptor(self):
        def limit_descriptors():       # only the three standard streams
            resource.setrlimit(resource.RLIMIT_NOFILE, (3, 3))

        result = subprocess.run([SHELL, "-c", "slopbox cat <<EOF\nbody\nEOF\nprintf '%s' $?"],
                                cwd=self.work, env=self.env, input=b"", capture_output=True,
                                preexec_fn=limit_descriptors, timeout=RUN_LIMIT)
        self.assertEqual((result.returncode, result.stdout), (0, b"1"))
        self.assertEqual(result.stderr, b"slopsh: redirect fd 0 (here-document): "
                                        b"Too many open files\n")

    def test_nesting_limits_with_a_small_stack(self):
        def small_stack():
            resource.setrlimit(resource.RLIMIT_STACK, (1 << 20, 1 << 20))

        def run(text):
            return subprocess.run([SHELL, "-c", text], cwd=self.work, env=self.env,
                                  capture_output=True, preexec_fn=small_stack, timeout=20)

        # A depth limit fails the whole top-level command with status 1.
        result = run("d() { for y in a; do while :; do d; break; done; done; }; d")
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"function calls nested too deeply", result.stderr)
        result = run("if :; then " * 100 + "printf deep" + "; fi" * 100)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"deep", b""))
        result = run("if :; then " * 101 + "printf deep" + "; fi" * 101)
        self.assertEqual((result.returncode, result.stdout), (2, b""))
        self.assertIn(b"compound commands nested too deeply", result.stderr)

    def test_deep_recursion_through_nested_bodies(self):
        # Regression (PR #25 review): recursion through nested loops or ifs
        # overflowed the stack (SIGSEGV) within the documented limits.
        def small_stack():
            resource.setrlimit(resource.RLIMIT_STACK, (1 << 20, 1 << 20))

        def run(text):
            return subprocess.run([SHELL, "-c", text], cwd=self.work, env=self.env,
                                  capture_output=True, preexec_fn=small_stack, timeout=20)

        loops = "while :; do " * 97 + "f; break 97; " + "done; " * 96 + "done"
        ifs = "if :; then " * 97 + "f" + "; fi" * 97
        for body in (loops, ifs):
            with self.subTest(body=body[:20]):
                result = run("f() { " + body + "; }; f; printf 'after:%s' \"$?\"\nprintf ' next'")
                self.assertEqual((result.returncode, result.stdout), (0, b"after:1 next"))
                self.assertIn(b"commands nested too deeply", result.stderr)
        # A limit abandons the whole top-level command, including enclosing loops.
        result = run("f() { " + "while :; do " * 50 + "f; break; " + "done; " * 50 + "}; f; "
                     "printf 'after:%s' \"$?\"")
        self.assertEqual((result.returncode, result.stdout), (0, b"after:1"))

    def test_here_document_body_after_substitution_is_rejected(self):
        # Regression (PR #25 review): the body after `)` ran as commands.
        self.command("x=$(slopbox cat <<EOF)\nprintf BODY-RAN\nEOF\nprintf '<%s>' \"$x\"",
                     status=2, output=b"", diagnostic=b"must have its body before the closing")
        self.command("x=$(slopbox cat <<EOF\nbody\nEOF\n); printf '<%s>' \"$x\"",
                     output=b"<body>")

    def test_compound_commands_span_lines_and_prompt(self):
        master, slave = os.openpty()
        try:
            with subprocess.Popen([SHELL], stdin=slave, stderr=slave, stdout=subprocess.PIPE,
                                  env=self.env, cwd=self.work) as child:
                try:
                    def read_until(marker):
                        output = b""
                        deadline = time.monotonic() + 5
                        while not output.endswith(marker):
                            remaining = max(0, deadline - time.monotonic())
                            self.assertTrue(select.select([master], [], [], remaining)[0],
                                            output)
                            output += os.read(master, 4096)
                        return output

                    read_until(b"slopsh$ ")
                    for line in (b"twice() {\n", b"  for i in 1 2; do\n",
                                 b"    cat <<EOF\n", b"$1$i\n", b"EOF\n", b"  done\n"):
                        os.write(master, line)
                        read_until(b"> ")
                    os.write(master, b"}\n")
                    read_until(b"slopsh$ ")
                    os.write(master, b"twice x; exit\n")
                    self.assertEqual(child.communicate(timeout=5)[0], b"x1\nx2\n")
                    self.assertEqual(child.returncode, 0)
                finally:
                    if child.poll() is None:
                        child.kill()
        finally:
            os.close(slave)
            os.close(master)


    # true, false, test and [ are builtins (D-029).

    def statuses(self, *conditions, cwd=None, stdin=None):
        """Runs each condition and returns the statuses as one string, e.g. "012"."""
        script = "; ".join(f"{c}; printf %s $?" for c in conditions)
        result = subprocess.run([SHELL, "-c", script], capture_output=True, env=self.env,
                                cwd=cwd or self.work, timeout=5,
                                stdin=subprocess.DEVNULL if stdin is None else stdin)
        self.assertEqual((result.returncode, result.stderr), (0, b""), result)
        return result.stdout.decode()

    def test_true_and_false(self):
        self.assertEqual(self.statuses("true", "false", "true ignored -x", "false 0",
                                       "! true", "! false"), "010110")
        # Builtins need no PATH lookup and no fork.
        result = subprocess.run([SHELL, "-c", "true && false || printf ok"],
                                capture_output=True, env={}, timeout=5)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"ok", b""))
        self.command("n=0; while true; do n=x$n; [ $n = xxx0 ] && break; done; "
                     "until false; do printf %s $n; break; done", output=b"xxx0")
        # Regular builtins come after functions, so a function may replace them.
        self.command("true() { printf f; return 1; }; true; printf %s $?", output=b"f1")
        self.command("false() { printf f; }; false; printf %s $?", output=b"f0")

    def test_test_argument_counts(self):
        # 0 arguments: false; 1: non-empty; 2: ! or unary; 3: binary, then ! and ( );
        # 4: ! or ( ).
        self.assertEqual(self.statuses(
            "test", "test x", "test ''", "test -n", "test !", "test '('",
            "test ! ''", "test ! x", "test -n ''", "test -z ''",
            "test x = x", "test ! = x", "test ! -n ''", "test '(' x ')'",
            "test '(' '' ')'", "test -n = -n", "test ! ! x", "test = = =",
            "test ! x = x", "test ! x != x", "test '(' -n x ')'", "test '(' ! '' ')'"),
            "1" "0" "1" "0" "0" "0"
            "0" "1" "1" "0"
            "0" "1" "0" "0"
            "1" "0" "0" "0"
            "1" "0" "0" "0")
        # [ is the same test with a closing ] that is not an operand.
        self.assertEqual(self.statuses("[ ]", "[ x ]", "[ '' ]", "[ ! '' ]", "[ ']' ]", "[ ] ]",
                                       "[ x = x ]", "[ ! x = y ]", "[ '(' x ')' ]"),
                         "101000000")

    def test_test_strings_and_integers(self):
        self.assertEqual(self.statuses(
            "[ abc = abc ]", "[ abc = abd ]", "[ abc != abd ]", "[ abc != abc ]",
            "[ a '<' b ]", "[ b '<' a ]", "[ B '<' a ]", "[ b '>' a ]", "[ a '>' a ]",
            "[ 'x y' = 'x y' ]", "[ -z abc ]", "[ -n abc ]"),
            "010101001010")
        self.assertEqual(self.statuses(
            "[ 2 -eq 2 ]", "[ 2 -eq 3 ]", "[ 2 -ne 3 ]", "[ 2 -ne 2 ]",
            "[ 3 -gt 2 ]", "[ 2 -gt 2 ]", "[ 2 -ge 2 ]", "[ 1 -ge 2 ]",
            "[ -5 -lt 2 ]", "[ 2 -lt 2 ]", "[ 2 -le 2 ]", "[ 3 -le 2 ]",
            "[ 007 -eq 7 ]", "[ +7 -eq 7 ]", "[ -0 -eq 0 ]", "[ 10 -gt 9 ]",
            "[ 9223372036854775807 -gt -9223372036854775808 ]",
            "[ -9223372036854775808 -lt -9223372036854775807 ]"),
            "010101010101000000")

    def test_test_files(self):
        root = self.make_files("f", "empty", "sub/")
        (root / "data").write_bytes(b"x")
        (root / "data").chmod(0o600)
        (root / "run").write_bytes(b"x")
        (root / "run").chmod(0o700)
        (root / "suid").touch(mode=0o755)
        (root / "suid").chmod(0o4755)
        (root / "sgid").touch(mode=0o755)
        (root / "sgid").chmod(0o2755)
        (root / "link").symlink_to("data")
        (root / "dangling").symlink_to("missing")
        os.link(root / "data", root / "hard")
        os.mkfifo(root / "fifo")
        os.utime(root / "data", ns=(2_000_000_000_000_000_000, 2_000_000_000_000_000_001))
        os.utime(root / "empty", ns=(2_000_000_000_000_000_000, 2_000_000_000_000_000_000))
        import socket
        listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.addCleanup(listener.close)
        previous = os.getcwd()
        os.chdir(root)
        try:
            listener.bind("sock")              # relative: the build path may exceed 108 bytes
        finally:
            os.chdir(previous)

        self.assertEqual(self.statuses(
            "[ -e data ]", "[ -e missing ]", "[ -e dangling ]", "[ -e link ]",
            "[ -f data ]", "[ -f sub ]", "[ -f link ]", "[ -d sub ]", "[ -d data ]",
            "[ -s data ]", "[ -s empty ]", "[ -s missing ]",
            "[ -h link ]", "[ -L dangling ]", "[ -L data ]", "[ -h missing ]",
            "[ -p fifo ]", "[ -p data ]", "[ -S sock ]", "[ -S data ]",
            "[ -c /dev/null ]", "[ -b /dev/null ]", "[ -c data ]",
            "[ -u suid ]", "[ -u data ]", "[ -g sgid ]", "[ -g data ]",
            "[ -r data ]", "[ -w data ]", "[ -x data ]", "[ -x run ]", "[ -x sub ]",
            "[ -r missing ]", "[ -x missing ]", cwd=root),
            "0" "1" "1" "0" "0" "1" "0" "0" "1"
            "0" "1" "1" "0" "0" "1" "1" "0" "1" "0" "1" "0" "1" "1" "0" "1" "0" "1"
            "0" "0" "1" "0" "0" "1" "1")
        self.assertEqual(self.statuses(
            "[ data -nt empty ]", "[ empty -nt data ]", "[ empty -ot data ]",
            "[ data -ot empty ]", "[ data -nt missing ]", "[ missing -nt data ]",
            "[ missing -ot data ]", "[ data -ot missing ]", "[ missing -nt missing ]",
            "[ data -ef hard ]", "[ data -ef link ]", "[ data -ef empty ]",
            "[ data -ef missing ]", "[ data -nt data ]", cwd=root),
            "01010101100111")
        with self.subTest("-r and -w are false for a mode-0 file"):
            if os.geteuid() == 0:
                self.skipTest("running as root, a mode-0 file is readable and writable")
            (root / "data").chmod(0)
            self.assertEqual(self.statuses("[ -r data ]", "[ -w data ]", "[ -e data ]",
                                           cwd=root), "110")

    def test_test_terminal(self):
        self.assertEqual(self.statuses("[ -t 0 ]", "[ -t 9 ]", "[ -t 2147483648 ]",
                                       "[ -t -1 ]"), "1111")
        primary, secondary = os.openpty()
        self.addCleanup(os.close, primary)
        try:
            self.assertEqual(self.statuses("[ -t 0 ]", "[ ! -t 0 ]", "[ -t 1 ]",
                                           stdin=secondary), "011")
        finally:
            os.close(secondary)

    def test_test_errors(self):
        cases = (
            ("[ a -eq 1 ]", b"slopsh: [: a: integer expected\n"),
            ("test 1 -lt ''", b"slopsh: test: : integer expected\n"),
            ("test 1 -lt 2x", b"slopsh: test: 2x: integer expected\n"),
            ("test - -eq 1", b"slopsh: test: -: integer expected\n"),
            ("test 1 -eq ' 1'", b"slopsh: test:  1: integer expected\n"),
            ("test '1 ' -eq 1", b"slopsh: test: 1 : integer expected\n"),
            ("[ 9223372036854775808 -gt 0 ]",
             b"slopsh: [: 9223372036854775808: integer out of range\n"),
            ("[ -9223372036854775809 -lt 0 ]",
             b"slopsh: [: -9223372036854775809: integer out of range\n"),
            ("[ 99999999999999999999999 -lt 0 ]",
             b"slopsh: [: 99999999999999999999999: integer out of range\n"),
            ("[ -t x ]", b"slopsh: [: x: integer expected\n"),
            ("[ -q x ]", b"slopsh: [: -q: unknown unary operator\n"),
            ("test x y", b"slopsh: test: x: unknown unary operator\n"),
            ("[ ! -q x ]", b"slopsh: [: -q: unknown unary operator\n"),
            ("[ x -eqq y ]", b"slopsh: [: -eqq: unknown binary operator\n"),
            ("test a b c d", b"slopsh: test: syntax error (four arguments)\n"),
            ("test 1 -eq 1 -a 2",
             b"slopsh: test: too many arguments (combine tests with && and ||)\n"),
            ("[ x = x", b"slopsh: [: missing ]\n"),
            ("[", b"slopsh: [: missing ]\n"),
        )
        for text, message in cases:
            with self.subTest(text=text):
                result = self.run_shell("-c", f"{text}; printf %s $?")
                self.assertEqual((result.returncode, result.stdout, result.stderr),
                                 (0, b"2", message))
        # A usage error is a false condition, not a fatal one. The shell's `!` turns
        # any non-zero status into 0; test's own `!` keeps the error.
        result = self.run_shell("-c", "if [ a -eq 1 ]; then printf t; else printf e; fi; "
                                "! [ a -eq 1 ]; printf %s $?; [ ! a -eq 1 ]; printf %s $?")
        self.assertEqual((result.returncode, result.stdout), (0, b"e02"))
        # Output errors do not apply: test writes nothing to stdout.
        result = self.run_shell("-c", "test x >&-; printf %s $?")
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"0", b""))

    # Stage 5 #6: signals and job control (D-030).

    def terminal(self):
        session = Terminal(self, self.env, self.work)
        self.addCleanup(session.close)
        session.read_until(b"slopsh$ ")
        return session

    def fifo(self, name="fifo"):
        path = self.work / name
        os.mkfifo(path)
        return path

    def end_fifo(self, name="fifo", limit=10):
        """Let the job that reads the FIFO reach its end. A plain open() for writing waits
        until a reader is there, so a job that never started would stop the suite (#509)."""
        deadline = time.monotonic() + limit
        while True:
            try:
                os.close(os.open(self.work / name, os.O_WRONLY | os.O_NONBLOCK))
                return
            except OSError as error:
                if error.errno != errno.ENXIO:
                    raise
            self.assertLess(time.monotonic(), deadline, f"no job reads {name}")
            time.sleep(0.01)

    def test_end_fifo_without_a_reader(self):
        self.fifo()
        with self.assertRaisesRegex(AssertionError, "no job reads fifo"):
            self.end_fifo(limit=0.1)

    def test_notice_of_a_late_job(self):
        # Regression (#519): `notice` waits for a job that stops only after a second.
        session = self.terminal()
        session.notice(b"[1] + Stopped (SIGTTIN)", session.run(b"{ slopbox sleep 1; cat; } &"))
        with self.assertRaisesRegex(AssertionError, "waiting for"):
            self.wait_for(lambda: False, "nothing", limit=0.1)

    def test_notice_of_a_quick_job(self):
        """A job that stops before the prompt after its own command is reported there, and only
        there. On a busy machine that happens to any job."""
        session = self.terminal()
        self.fifo()
        session.send(b"cat & cat fifo\n")
        output = session.read_until(b"[1] ") + session.read_until(b"\r\n")
        job = int(output.split()[-1])
        self.wait_for(lambda: ended_or_stopped(job), "`cat` to stop")
        self.end_fifo()                        # the end of the command in the foreground
        output += session.read_until(b"slopsh$ ")
        self.assertIn(b"[1] + Stopped (SIGTTIN) cat\r\n", output)
        session.notice(b"[1] + Stopped (SIGTTIN) cat\r\n", output)
        self.assertNotIn(b"Stopped", session.run(b""))
        # A wrong notice fails, and the message shows it.
        with self.assertRaisesRegex(AssertionError, r"Done.* not found in .*Stopped \(SIGTTIN\)"):
            session.notice(b"[1] + Done cat\r\n", output)

    def test_background_lists_and_last_pid(self):
        self.command("printf '[%s]' \"$!\"", output=b"[]")
        # The list runs concurrently; `wait` collects it and `$!` names it.
        self.command("{ printf a; exit 3; } & wait $!; printf '%s' $?", output=b"a3")
        self.command("(exit 2) & a=$!; (exit 5) & b=$!; wait $a $b; printf %s $?",
                     output=b"5")
        self.command("printf x && printf y & wait; printf ' %s' $?", output=b"xy 0")
        self.command("false || printf z & wait", output=b"z")
        self.command("! true & wait $!; printf %s $?", output=b"1")
        # `&` ends an and-or list like `;`, also in compound commands.
        self.command("for i in 1 2; do printf $i & wait; done; { printf c & }; wait",
                     output=b"12c")
        result = self.run_shell("-c", ": & p=$!; wait; printf %s \"$p\"")
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        self.assertTrue(result.stdout.isdigit() and int(result.stdout) > 1, result)

    def test_background_without_job_control(self):
        # A script's background job reads /dev/null unless redirected ...
        self.command("cat & wait; cat", data=b"data", output=b"data")
        self.command("{ cat <&3 & wait; } 3<&0", data=b"kept", output=b"kept")
        # ... and ignores SIGINT and SIGQUIT, but not SIGTERM.
        self.fifo()
        self.command("cat fifo & p=$!; slopbox kill -INT $p; slopbox kill -QUIT $p; "
                     "slopbox kill -0 $p && printf alive; slopbox kill $p; wait $p; "
                     "printf ' %s' $?", output=b"alive 143")

    def test_wait_errors(self):
        self.command("wait 2147483647; printf %s $?", output=b"127")
        self.command("wait %3; printf %s $?", output=b"127",
                     diagnostic=b"slopsh: wait: %3: no such job\n")
        self.command("wait bad; printf %s $?", output=b"127",
                     diagnostic=b"slopsh: wait: bad: not a job or process ID\n")
        self.command("wait; printf %s $?", output=b"0")
        # A finished job is forgotten once waited for.
        self.command(": & p=$!; wait $p; wait $p; printf %s $?", output=b"127")

    def test_jobs_without_job_control(self):
        self.fifo()
        result = self.run_shell("-c", "cat fifo >/dev/null & jobs; jobs -p; jobs -l %1; "
                                "jobs %cat; jobs %?fifo; slopbox kill $!; wait; jobs")
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        lines = result.stdout.decode().splitlines()
        self.assertEqual(lines[0], "[1] + Running cat fifo >/dev/null")
        self.assertTrue(lines[1].isdigit(), lines)
        self.assertEqual(lines[2], f"[1] + {lines[1]} Running cat fifo >/dev/null")
        self.assertEqual(lines[3:], ["[1] + Running cat fifo >/dev/null"] * 2)
        # `wait` forgets the jobs it collected.
        self.command("(exit 4) & wait; jobs", output=b"")
        # A finished job is listed once with its result, then forgotten. (Poll until
        # it has ended; jobs writes to a file, since a pipeline stage has no table.)
        poll = ("until jobs >list; c=$(cat list); case $c in *Running*) false;; esac; "
                "do :; done; cat list; jobs")
        self.command("(exit 4) & " + poll, output=b"[1] + Done(4) (exit 4)\n")
        self.command("(exit 0) & " + poll, output=b"[1] + Done (exit 0)\n")
        self.command("cat fifo & slopbox kill $!; " + poll,
                     output=b"[1] + Terminated (SIGTERM) cat fifo\n")
        for text, message in (("jobs -x", b"slopsh: usage: jobs [-l | -p] [JOB...]\n"),
                              ("jobs %1", b"slopsh: jobs: %1: no such job\n"),
                              ("fg", b"slopsh: fg: no job control\n"),
                              ("bg %1", b"slopsh: bg: no job control\n")):
            with self.subTest(text=text):
                result = self.run_shell("-c", text + "; printf %s $?")
                self.assertEqual(result.stderr, message)
                self.assertEqual(result.stdout, b"2" if "-x" in text else b"1")

    def test_trap_runs_between_commands(self):
        kill = "slopbox kill -USR1 $$"
        self.command(f"trap 'printf caught' USR1; {kill}; printf ' after'",
                     output=b"caught after")
        # The action sees the status before it; that status is kept afterwards.
        self.command(f"trap 'printf \"[%s]\" $?; false' USR1; (exit 3); {kill} || :; "
                     f"(exit 4); {kill}; printf ' %s' $?", output=b"[0][0] 0")
        self.command(f"trap 'printf one' USR1; trap 'printf two' USR1; {kill}",
                     output=b"two")
        # Inside a loop and a function, between their commands.
        self.command(f"trap 'printf T' USR1; f() {{ {kill}; printf f; }}; "
                     f"for i in 1 2; do f; done", output=b"TfTf")
        # An action may change the trap, or call exit (which still runs EXIT).
        self.command(f"trap 'printf a; trap - USR1' USR1; {kill}; trap", output=b"a")
        self.command(f"trap 'printf bye' EXIT; trap 'exit 7' USR1; {kill}; printf no",
                     status=7, output=b"bye")

    def test_trap_exit(self):
        self.command("trap 'printf bye' EXIT; printf 'hi '", output=b"hi bye")
        self.command("trap 'printf bye' EXIT; exit 3", status=3, output=b"bye")
        self.command("trap 'printf \"%s\" $?' EXIT; (exit 5)", status=5, output=b"5")
        self.command("trap 'exit 4' EXIT; exit 2", status=4)
        self.command("f() { exit 6; }; trap 'printf x' EXIT; f; printf no",
                     status=6, output=b"x")
        # A subshell runs only an EXIT trap it set itself.
        self.command("trap 'printf main' EXIT; (printf 'sub '); "
                     "(trap 'printf \"sub-exit \"' EXIT; printf 'sub ')",
                     output=b"sub sub sub-exit main")
        self.command("trap 'printf x' EXIT; trap - EXIT", output=b"")
        self.command("trap 'printf x' 0; trap", output=b"trap -- 'printf x' EXIT\nx")

    def test_trap_ignore_reset_and_listing(self):
        kill = "slopbox kill -USR1 $$"
        # '' ignores the signal, for the shell and for the commands it starts.
        self.command(f"trap '' USR1; {kill}; printf a; {SHELL} -c '{kill}; printf b'",
                     output=b"ab")
        result = self.run_shell("-c", f"trap '' USR1; trap - USR1; {kill}; printf no")
        self.assertEqual((result.returncode, result.stdout), (-signal.SIGUSR1, b""))
        # A number as the first operand resets every operand.
        result = self.run_shell("-c", f"trap 'printf x' USR1 USR2; trap 12; trap; "
                                f"trap 1 10; trap; {kill}")
        self.assertEqual((result.returncode, result.stdout),
                         (-signal.SIGUSR1, b"trap -- 'printf x' USR1\n"))
        self.command("trap \"printf 'a b'\" INT; trap '' SIGQUIT; trap -- - 2; trap 'x' 15; "
                     "trap \"it's\" HUP; trap",
                     output=b"trap -- 'it'\\''s' HUP\ntrap -- '' QUIT\ntrap -- 'x' TERM\n")
        # A signal ignored when a script starts cannot be trapped or reset (POSIX).
        result = subprocess.run(
            [SHELL, "-c", f"trap 'printf no' USR1; trap - USR1; trap; {kill}; printf alive"],
            capture_output=True, env=self.env, cwd=self.work, timeout=5,
            preexec_fn=lambda: signal.signal(signal.SIGUSR1, signal.SIG_IGN))
        self.assertEqual((result.returncode, result.stdout, result.stderr),
                         (0, b"alive", b""))

    def test_trap_errors(self):
        for text, status, message in (
                ("trap x BOGUS", 1, b"slopsh: trap: BOGUS: invalid signal\n"),
                ("trap x 32", 1, b"slopsh: trap: 32: invalid signal\n"),
                ("trap x KILL", 1, b"slopsh: trap: KILL: cannot be trapped\n"),
                ("trap x SIGSTOP USR1", 1, b"slopsh: trap: SIGSTOP: cannot be trapped\n"),
                ("trap 99", 1, b"slopsh: trap: 99: invalid signal\n"),
                ("trap x", 2, b"slopsh: usage: trap [ACTION CONDITION...]\n")):
            with self.subTest(text=text):
                result = self.run_shell("-c", f"{text}; printf %s $?")
                self.assertEqual((result.stdout, result.stderr),
                                 (str(status).encode(), message))
        # The valid conditions of a mixed list are still set.
        self.command("trap x SIGSTOP USR1 2>/dev/null; trap", output=b"trap -- 'x' USR1\n")
        # A syntax error in an action is reported when it runs.
        self.command("trap 'printf (' USR1; slopbox kill -USR1 $$; printf ' %s' $?",
                     output=b" 0", diagnostic=b"slopsh: trap: ")
        # trap is a special builtin: a function cannot replace it.
        self.command("trap() { :; }", status=1,
                     diagnostic=b"trap: a special builtin cannot be redefined")

    def test_wait_is_interrupted_by_a_trapped_signal(self):
        self.fifo()
        child = subprocess.Popen(
            [SHELL, "-c", "trap 'printf T' USR1; cat fifo >/dev/null & : >started; wait $!; "
             "printf ' %s ' $?; slopbox kill $!; wait $!; printf %s $?"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=self.env, cwd=self.work)
        try:
            self.wait_for((self.work / "started").exists, "the line before `wait`")
            self.wait_for(lambda: asleep(child.pid), "`wait` to block")
            child.send_signal(signal.SIGUSR1)
            output, errors = child.communicate(timeout=5)
        finally:
            if child.poll() is None:
                child.kill()
        # POSIX: the trap runs as soon as `wait` returns, before the next command.
        self.assertEqual((child.returncode, output, errors), (0, b"T 138 143", b""))

    def test_interactive_ctrl_c(self):
        session = self.terminal()
        # At the prompt: the line being typed is dropped.
        session.send(b"printf partial")
        session.send(b"\x03")
        session.read_until(b"slopsh$ ")
        self.assertIn(b"130", session.run(b"printf %s $?"))
        session.send(b"printf 'unfinished\n")
        session.read_until(b"> ")
        session.send(b"\x03")
        session.read_until(b"slopsh$ ")
        self.assertNotIn(b"unfinished", session.run(b"printf ok"))
        # A foreground command ends; the rest of the line is abandoned.
        session.send(b"cat; printf after\n")
        session.read_until(b"cat; printf after\r\n")
        session.foreground()
        session.send(b"\x03")
        output = session.read_until(b"slopsh$ ")
        self.assertNotIn(b"after", output)
        self.assertIn(b"130", session.run(b"printf %s $?"))
        # A loop of builtins in the shell itself stops too.
        session.send(b"while true; do : >looping; done\n")
        self.wait_for((self.work / "looping").exists, "the loop")
        session.send(b"\x03")
        session.read_until(b"slopsh$ ")
        self.assertIn(b"130", session.run(b"printf %s $?"))
        # With a trap, Ctrl-C runs it (and still drops the line at the prompt).
        session.run(b"trap 'printf trapped' INT")
        session.send(b"\x03")
        self.assertIn(b"trapped", session.read_until(b"slopsh$ "))
        # Ignored (''): commands inherit SIG_IGN, so Ctrl-C does not end them.
        session.run(b"trap '' INT")
        session.send(b"cat\n")
        session.read_until(b"cat\r\n")
        session.foreground()
        session.send(b"\x03")
        session.read_until(b"^C")
        session.send(b"\x04")
        session.read_until(b"slopsh$ ")
        self.assertIn(b"\r\n0", session.run(b"printf %s $?"))
        session.send(b"exit 9\n")
        self.assertEqual(session.child.wait(timeout=5), 9)

    def test_interactive_job_control(self):
        self.fifo()
        session = self.terminal()
        # `&` prints the job number and pid; jobs lists it.
        started = session.run(b"cat fifo >/dev/null &")
        self.assertRegex(started, rb"\[1\] \d+\r\n")
        self.assertIn(b"[1] + Running cat fifo >/dev/null\r\n", session.run(b"jobs"))
        self.end_fifo()                        # cat reads EOF and ends
        session.notice(b"[1] + Done cat fifo >/dev/null\r\n", started)
        self.assertNotIn(b"[1]", session.run(b"jobs"))

        # Ctrl-Z stops the foreground job; bg resumes it in the background.
        session.send(b"cat fifo >/dev/null\n")
        session.read_until(b"cat fifo >/dev/null\r\n")
        session.foreground()
        session.send(b"\x1a")
        self.assertIn(b"[1] + Stopped (SIGTSTP) cat fifo >/dev/null\r\n",
                      session.read_until(b"slopsh$ "))
        self.assertIn(b"148", session.run(b"printf %s $?"))
        self.assertIn(b"[1] cat fifo >/dev/null &\r\n", session.run(b"bg"))
        self.assertIn(b"[1] + Running", session.run(b"jobs"))
        listing = session.run(b"jobs -l")
        self.end_fifo()
        session.notice(b"[1] + Done cat fifo >/dev/null\r\n", listing)

        # A background job reading the terminal stops; fg gives it the terminal.
        session.notice(b"[1] + Stopped (SIGTTIN) cat\r\n", session.run(b"cat &"))
        session.send(b"fg %1\n")
        session.read_until(b"fg %1\r\ncat\r\n")
        # slopbox cat writes what it read at end of input (Ctrl-D).
        session.send(b"typed\n")
        session.read_until(b"typed\r\n")       # the terminal's echo
        session.send(b"\x04")
        self.assertIn(b"typed\r\n", session.read_until(b"slopsh$ "))
        self.assertIn(b"\r\n0", session.run(b"printf %s $?"))

        # A pipeline is one job: Ctrl-Z stops both stages, Ctrl-C ends both.
        session.send(b"cat | cat\n")
        session.read_until(b"cat | cat\r\n")
        session.foreground(2)
        session.send(b"\x1a")
        self.assertIn(b"Stopped (SIGTSTP) cat | cat", session.read_until(b"slopsh$ "))
        session.send(b"fg\n")
        session.read_until(b"cat | cat\r\n")
        session.send(b"\x03")
        session.read_until(b"slopsh$ ")
        self.assertNotIn(b"[1]", session.run(b"jobs"))

        # Job specs and errors.
        session.run(b"cat fifo >/dev/null & cat fifo >/dev/null &")
        listing = session.run(b"jobs")
        self.assertIn(b"[1] - Running", listing)
        self.assertIn(b"[2] + Running", listing)
        self.assertIn(b"ambiguous job", session.run(b"fg %cat"))
        self.assertIn(b"no such job", session.run(b"fg %7"))
        self.assertIn(b"usage: fg [JOB]", session.run(b"fg %1 %2"))
        self.end_fifo()
        session.send(b"exit 0\n")
        self.assertEqual(session.child.wait(timeout=5), 0)

    def test_job_control_restores_terminal_modes(self):
        session = self.terminal()
        session.send(b"cat\n")
        session.read_until(b"cat\r\n")
        session.foreground()
        modes = termios.tcgetattr(session.primary)
        modes[3] &= ~termios.ECHO               # the job turns echo off
        termios.tcsetattr(session.primary, termios.TCSANOW, modes)
        session.send(b"\x1a")
        session.read_until(b"slopsh$ ")
        self.assertTrue(termios.tcgetattr(session.primary)[3] & termios.ECHO,
                        "the shell's modes are back after Ctrl-Z")
        session.send(b"fg\n")
        session.read_until(b"fg\r\ncat\r\n")
        self.wait_for(lambda: not termios.tcgetattr(session.primary)[3] & termios.ECHO,
                      "fg to restore the job's modes")
        session.send(b"\x04")
        session.read_until(b"slopsh$ ")
        self.assertTrue(termios.tcgetattr(session.primary)[3] & termios.ECHO,
                        "the shell's modes are back after the job ends")

    # Regressions from the PR #28 review.

    def test_trap_chld_ignore_keeps_waiting(self):
        # SIG_IGN for SIGCHLD would make the kernel reap children: no statuses.
        self.command("trap '' CHLD; (exit 3); printf %s $?; trap", output=b"3trap -- '' CHLD\n")
        self.command("(exit 4) & trap '' CHLD; wait $!; printf %s $?", output=b"4")
        # The same when the shell starts with SIGCHLD ignored.
        result = subprocess.run(
            [SHELL, "-c", "(exit 3); printf %s $?; (exit 5) & wait $!; printf %s $?"],
            capture_output=True, env=self.env, cwd=self.work, timeout=5,
            preexec_fn=lambda: signal.signal(signal.SIGCHLD, signal.SIG_IGN))
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"35", b""))

    def test_trap_chld_action_with_a_command_runs_once(self):
        # The action's own commands (cat, and printf, which is slopbox here) raise
        # SIGCHLD; that must not queue the trap again. Each child of the script does.
        self.command("trap 'cat </dev/null; printf c' CHLD; (exit 0)", output=b"c")
        self.command("trap 'cat </dev/null; printf c' CHLD; (exit 0); (exit 0); : ",
                     output=b"cc")

    def test_trap_chld_job_ending_during_the_action_runs_it_again(self):
        # The first action ends the background cat and waits for it, so the job's
        # SIGCHLD arrives while the action runs. It must not be discarded with the
        # action's own: the action runs a second time.
        self.fifo()
        self.command("cat fifo >/dev/null & p=$!; n=; "
                     "trap 'n=x$n; case $n in x) : >fifo; wait $p;; esac' CHLD; (exit 0); "
                     "case $n in xx) printf ok;; *) printf %s $n;; esac", output=b"ok")

    def read_pipe(self, pipe, marker, limit):
        """Reads from a program's output until `marker` is there."""
        deadline = time.monotonic() + limit
        output = b""
        while marker not in output:
            remaining = deadline - time.monotonic()
            ready = remaining > 0 and select.select([pipe], [], [], remaining)[0]
            self.assertTrue(ready, f"waiting for {marker!r}: {output!r}")
            data = os.read(pipe.fileno(), 4096)
            self.assertTrue(data, f"output ended before {marker!r}: {output!r}")
            output += data
        return output

    def test_read_pipe_has_a_limit(self):
        read_end, write_end = os.pipe()
        with open(read_end, "rb") as pipe:
            with open(write_end, "wb", buffering=0) as writer:
                writer.write(b"some")
                with self.assertRaisesRegex(AssertionError, "waiting for b'ready': b'some'"):
                    self.read_pipe(pipe, b"ready", 0.1)
            with self.assertRaisesRegex(AssertionError, "output ended before b'ready'"):
                self.read_pipe(pipe, b"ready", 10)

    def test_job_table_limit_and_many_job_operands(self):
        # Hold every job on a pipe the test closes, so none ends early.
        read_end, write_end = os.pipe()
        try:
            words = " ".join(str(i) for i in range(1, 129))
            operands = " ".join(f"%{i}" for i in range(1, 71))
            # Background jobs read /dev/null, so the pipe (stdin) is passed as fd 3.
            script = (f"{{ for a in 1 2 3 4 5 6 7 8; do for b in {words}; do cat <&3 & "
                      f"done; done; }} 3<&0; jobs {operands} >list; wc <list; "
                      "cat & printf '%s ready\\n' $?; wait; printf %s $?")
            child = subprocess.Popen([SHELL, "-c", script], stdin=read_end,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                     env=self.env, cwd=self.work)
            os.close(read_end)
            read_end = -1
            try:
                lines = self.read_pipe(child.stdout, b"ready", 60)
                os.close(write_end)
                write_end = -1
                output, errors = child.communicate(timeout=60)
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait()
        finally:
            for fd in (read_end, write_end):
                if fd >= 0:
                    os.close(fd)
        # All 70 operands are listed; the 1,025th job is refused before it starts.
        self.assertEqual(child.returncode, 0)
        counts, ready, status = (lines + output).split(b"\n")
        self.assertEqual((counts.split()[0], ready, status), (b"70", b"1 ready", b"0"))
        self.assertEqual(errors, b"slopsh: too many unfinished jobs (1024)\n")

    # Stage 5 #7: "$@" and $*.

    def test_all_positional_parameters(self):
        fn = 'f() { printf "[%s]" "$#" "$@"; printf "|"; }; '
        # "$@" keeps each parameter one argument, including empty ones and spaces.
        self.command(fn + 'f a "b c" ""; f; f "$@"', "sh", "x", "y z",
                     output=b"[3][a][b c][]|[0]|[2][x][y z]|")
        # Regression (PR #29 review): an empty first parameter kept every field, and
        # an only parameter that is empty is still one field, quoted or not (slopsh
        # never deletes empty fields, D-027).
        self.command(fn + 'f "$@"; f "$@" "$@"; f $@ $*', "sh", "", "x",
                     output=b"[2][][x]|[4][][x][][x]|[4][][x][][x]|")
        self.command(fn + 'f "$@"; f $@; f "$@"$@', "sh", "", output=b"[1][]|[1][]|[1][]|")
        self.command(fn + 'f "$@"', "sh", "", "", output=b"[2][][]|")
        # Text around "$@" joins the first and last fields.
        self.command('printf "[%s]" "a$@b" "<$@>"', "sh", "1", "2",
                     output=b"[a1][2b][<1][2>]")
        # With no parameters a word of only "$@" is no argument at all; anything else
        # in the word keeps one (possibly empty) argument.
        self.command(fn + """g() { f "$@" "$@"$@ "x$@" ''"$@" ""$@ "$*"; }; g""",
                     output=b"[4][x][][][]|")
        # "$*" is one argument joined by spaces; unquoted $* and ${@}/${*} as above.
        self.command('printf "[%s]" "$*" $* ${@} "${*}"', "sh", "a b", "c",
                     output=b"[a b c][a b][c][a b][c][a b c]")
        self.command('printf "[%s]" "${#}" "${?}" "${1}"', "sh", "p", output=b"[1][0][p]")
        # Where one string is needed, the parameters are joined by spaces.
        self.command('x="$@"; printf "[%s]" "$x"; case "$@" in "a b") printf ok;; esac; '
                     'cat <<EOF\n$@|$*\nEOF\nprintf "%s" "$@" >"$@"; cat "a b"',
                     "sh", "a", "b", output=b"[a b]oka b|a b\nab")
        # for and functions see the same fields; positional parameters are restored.
        self.command('for x in "$@"; do printf "(%s)" "$x"; done; '
                     'h() { printf "{%s}" "$@"; }; h "$@" end; printf "%s" "$#"',
                     "sh", "1 2", "3", output=b"(1 2)(3){1 2}{3}{end}2")
        # Expanded text is never a pattern; a multi-field word is not globbed.
        self.make_files("g", "a1", "a2")
        self.command('cd g; printf "[%s]" "$@"* $@', "sh", "a", "*",
                     output=b"[a][**][a][*]")
        self.command('cd g; printf "[%s]" "$@"*', "sh", "a", output=b"[a1][a2]")

    def test_all_positional_parameters_errors(self):
        for text, message in (("printf %s ${@x}", b"expected '}' after parameter"),
                              ("printf %s ${-x}", b"expected '}' after parameter")):
            with self.subTest(text=text):
                self.command(text, status=2, output=b"", diagnostic=message)
        # "$@" is bounded by the argument limit like any other expansion.
        self.make_files("many", *(f"{i:04d}" for i in range(2100)))
        self.command('cd many; f() { printf x "$@" "$@"; }; f *; printf " %s" $?',
                     output=b" 1", diagnostic=b"slopsh: word expansion: too many arguments\n")

    def test_reserved_words_only_unquoted_in_command_position(self):
        self.command("printf '%s ' if then done; 'if' 2>/dev/null; printf %s $?; "
                     "\\if 2>/dev/null; printf ' %s' $?", output=b"if then done 127 127")

    def test_documented_deviations(self):
        # Each case pins a deviation listed in docs/slopsh/README.md ("Deviations from POSIX").
        for text, message in (
                ("printf %s `printf x`", b"backquote substitution is not supported"),
                ("printf a <>f", b"expected redirection operand"),
                ("printf a 10>f", b"slopsh: -c:1:")):
            with self.subTest(text=text):
                self.command(text, status=2, output=b"", diagnostic=message)
        for builtin in ("kill -0 $$", "type cd", "alias x=y"):
            with self.subTest(builtin=builtin):
                result = self.run_shell("-c", f"{builtin}; printf %s $?")
                self.assertEqual(result.stdout, b"127", result)
        # No field splitting, expansions never act as patterns; `~` with HOME unset
        # stays as written.
        self.make_files("g", "a1")
        self.command('x="a b"; y="*"; cd g; printf "[%s]" ~ $x $y', output=b"[~][a b][*]")
        # PPID, LINENO, IFS and PS1 are not set by the shell.
        self.command('printf "[%s]" "$PPID" "$LINENO" "$IFS" "$PS1"', output=b"[][][][]")
        # A usage error in a special builtin other than exit does not end the script.
        self.command("export bad-name=1; printf ' after %s' $?", output=b" after 2",
                     diagnostic=b"invalid variable name")

    def test_prefix_assignments(self):
        # A program gets them in its environment only; they are expanded after the
        # command's other words and in order.
        environment = b"PATH=" + str(self.work).encode() + b"\nINHERITED=parent\n"
        self.command("""x=old; x=new y=$x printf '%s|' "$x"; x=new y=$x env >env-out
printf '%s|' "$x"; cat env-out; env""",
                     output=b"old|old|" + environment + b"x=new\ny=new\n" + environment)
        # A function: exported while it runs, then the old value and state return.
        self.command("""show() { printf '%s|' "$x"; env | slopbox grep 'x='; x=changed; }
x=old; x=tmp show; printf '%s|' "$x"; env | slopbox grep -c 'x='
unset x; x=tmp show; printf '[%s]' "${x}"
peek() { env | slopbox grep INHERITED=; }; INHERITED=tmp peek; env | slopbox grep INHERITED=""",
                     output=b"tmp|x=tmp\nold|0\ntmp|x=tmp\n[]INHERITED=tmp\nINHERITED=parent\n")
        # A regular builtin: only while it runs. A special builtin: in the shell, not
        # exported.
        (self.work / "home").mkdir()
        self.command(f"""HOME={self.work}/home cd; printf '%s|%s|' "$PWD" "$HOME"
x=1 :; printf '%s|' "$x"; env | slopbox grep -c 'x='; :""",
                     output=f"{self.work}/home||1|0\n".encode())
        # With no command name left, they stay in the shell; NAME=VALUE after the
        # command name is an argument.
        self.command("""x=1 "$@"; printf '%s|' "$x"; printf '%s|' a=b; x=2 slopbox printf '%s' x=3""",
                     output=b"1|a=b|x=3")
        # PATH from a prefix assignment is used for the search; pipelines and
        # background commands get them too.
        self.command("""PATH=/nonexistent printf a; printf '%s|' "$?"
x=1 env | slopbox grep 'x='; x=2 env >bg & wait; slopbox grep 'x=' bg""",
                     output=b"127|x=1\nx=2\n", diagnostic=b"printf: No such file or directory")
        # They are expanded after the redirections.
        (self.work / "input").write_bytes(b"from-file")
        self.command("""x=$(cat) env <input | slopbox grep 'x='""", output=b"x=from-file\n")

    def test_prefix_assignment_errors(self):
        for text in ("readonly x=1; x=2 printf no", "readonly x; x=2 env",
                     "readonly x=1; x=2", "readonly x; y=1 x=2 :",
                     "readonly x; f() { :; }; x=2 f", "readonly x; x=2 cd /"):
            with self.subTest(text=text):
                self.command(f"{text}; printf after", status=1, output=b"",
                             diagnostic=b"slopsh: x: readonly variable")
        # The EXIT trap still runs; a subshell's error ends only the subshell.
        self.command("trap 'printf trap' EXIT; readonly x=1; x=2 printf no; printf no",
                     status=1, output=b"trap", diagnostic=b"readonly variable")
        self.command("readonly x=1; (x=2 printf no; printf no); printf '%s' \"$?\"",
                     output=b"1", diagnostic=b"readonly variable")
        self.command("readonly y; y=$(printf side >side) printf no", status=1,
                     diagnostic=b"readonly variable")
        self.assertFalse((self.work / "side").exists())

    def test_readonly(self):
        self.command("""readonly a=1 'b=it'"'"'s' c; readonly a; export a
printf '%s|' "$a" "$b"; env | slopbox grep 'a='; readonly; readonly -p; readonly --""",
                     output=b"1|it's|a=1\n" + b"readonly a='1'\nreadonly b='it'\\''s'\nreadonly c\n" * 3)
        # The listing can be read back by the shell.
        listing = self.command("readonly a=1 'b=x y' c; readonly -p").stdout
        (self.work / "readback").write_bytes(listing + b"readonly -p\n")
        self.assertEqual(self.run_shell("readback").stdout, listing)
        # readonly inside a function on a local name ends with the call.
        self.command("""f() { local v=1; readonly v; unset v; printf '%s|' "$?"; }; f; v=3; printf '%s' "$v" """,
                     output=b"1|3", diagnostic=b"slopsh: v: readonly variable")
        self.command("""f() { readonly g=1; }; f; g=2""", status=1,
                     diagnostic=b"slopsh: g: readonly variable")

    def test_readonly_errors(self):
        # Changing a readonly variable through a builtin fails and the script goes on.
        for text, message in (("unset r", b"slopsh: r: readonly variable"),
                              ("export r=2", b"slopsh: r: readonly variable"),
                              ("f() { local r; }; f", b"slopsh: r: readonly variable"),
                              ("readonly r=2", b"slopsh: r: readonly variable"),
                              ("readonly u; export u", b"slopsh: u: readonly variable"),
                              ("readonly PWD; cd /", b"slopsh: PWD: readonly variable")):
            with self.subTest(text=text):
                self.command(f"readonly r=1; {text}; printf '%s %s' \"$?\" \"$r\"",
                             output=b"1 1", diagnostic=message)
        # A for loop on a readonly name is an assignment error: the script ends.
        self.command("readonly r; for r in a; do printf no; done; printf no", status=1,
                     output=b"", diagnostic=b"slopsh: r: readonly variable")
        for text, message in (("readonly -x", b"usage: readonly"),
                              ("readonly -p x", b"usage: readonly"),
                              ("readonly bad-name=1", b"bad-name=1: invalid variable name"),
                              ("readonly 1x", b"1x: invalid variable name")):
            with self.subTest(text=text):
                self.command(f"{text}; printf '%s' \"$?\"", output=b"2", diagnostic=message)
        self.command("readonly() { :; }", status=1,
                     diagnostic=b"special builtin cannot be redefined")

    def test_exec(self):
        # Without a command, its redirections stay in effect.
        self.command("""exec 3>three; printf a >&3; exec 3>&-; cat three
printf b >&3; printf '|%s|' "$?"; exec >out; printf c; exec >&2 2>/dev/null; cat out""",
                     output=b"a|1|", diagnostic=b"c")
        # With one, the program replaces the shell; traps do not run.
        self.command("trap 'printf trap' EXIT; X=1 exec -- env; printf no",
                     output=b"PATH=" + str(self.work).encode() + b"\nINHERITED=parent\nX=1\n")
        self.command("x=1; exec env", output=b"PATH=" + str(self.work).encode() +
                     b"\nINHERITED=parent\n")
        self.command("exec 2>&1 printf %s a; printf no", output=b"a")
        self.command("exec printf a | cat; exec; printf b", output=b"ab")
        self.command("exec 3>kept; x=1 exec; printf '%s' \"$x\"; printf c >&3; cat kept",
                     output=b"1c")
        # Regression (PR #31 review): through `command`, exec is not special, so a
        # prefix assignment without a program is temporary; the descriptors stay.
        self.command("""x=old; x=new command exec 3>kept2; printf '%s' "$x"; printf d >&3; cat kept2""",
                     output=b"oldd")

    def test_exec_errors(self):
        (self.work / "plain").write_bytes(b"#!/nonexistent\n")
        for text, status, message in (("exec nosuch", 127, b"nosuch: No such file"),
                                      ("f() { :; }; exec f", 127, b"f: No such file"),
                                      ("exec ./plain", 126, b"./plain: Permission denied"),
                                      ("exec <missing", 1, b"redirect fd 0 (missing)"),
                                      ("exec <missing printf no", 1, b"redirect fd 0")):
            with self.subTest(text=text):
                self.command(f"trap 'printf trap' EXIT; {text}; printf no", status=status,
                             output=b"trap", diagnostic=message)
        # Through `command`, a redirection error does not end the shell.
        self.command("command exec <missing; printf '%s' \"$?\"", output=b"1",
                     diagnostic=b"redirect fd 0 (missing)")
        # Regression (PR #31 review): when a later redirection fails, the earlier
        # ones are undone, so the shell keeps its stdout.
        self.command("command exec 1>&- 2>/dev/null/review; printf 'after %s' \"$?\"",
                     output=b"after 1", diagnostic=b"redirect fd 2 (/dev/null/review)")
        session = self.terminal()
        session.run(b"exec 1>&- 2>/dev/null/review")
        # The marker is formatted, so the echoed input line cannot match it.
        self.assertIn(b"still-here", session.run(b"printf '%s-%s' still here"))
        # A failed exec in a pipeline stage ends only that stage.
        self.command("exec nosuch | cat; printf '%s' \"$?\"", output=b"0",
                     diagnostic=b"nosuch")

    def test_command(self):
        (self.work / "only-here").symlink_to(BOX)
        self.command("""env() { printf function; }; command env | slopbox grep -c PATH=
x=1 command :; printf '[%s]' "$x"; x=1 command env | slopbox grep 'x='
command command env | slopbox grep -c PATH=; command; printf '%s|' "$?"
command : <missing; printf '%s|' "$?" """,
                     output=b"1\n[]x=1\n1\n0|1|", diagnostic=b"redirect fd 0 (missing)")
        work = str(self.work).encode()
        self.command("f() { :; }; command -v f cd exec if command printf ./printf",
                     output=b"f\ncd\nexec\nif\ncommand\n" + work + b"/printf\n./printf\n")
        self.command("f() { :; }; command -V f cd exec if printf",
                     output=b"f is a function\ncd is a shell builtin\n"
                            b"exec is a special shell builtin\nif is a reserved word\n"
                            b"printf is " + work + b"/printf\n")
        # -p searches the default PATH (/bin:/usr/bin) instead of $PATH.
        self.command("command -v only-here; command -pv only-here; printf '%s' \"$?\"",
                     output=work + b"/only-here\n1")
        # An empty PATH component (the current directory) gives a relative name.
        self.command("PATH=/nonexistent: command -v only-here", output=b"only-here\n")

    def test_command_errors(self):
        self.command("command -v nosuch '' ./missing; printf '%s' \"$?\"", output=b"1")
        self.command("command -V nosuch; printf '%s' \"$?\"", output=b"1",
                     diagnostic=b"slopsh: command: nosuch: not found")
        self.command("command nosuch; printf '%s' \"$?\"", output=b"127",
                     diagnostic=b"nosuch: No such file or directory")
        for text in ("command -x printf", "command -v", "command -V -- "):
            with self.subTest(text=text):
                self.command(f"{text}; printf '%s' \"$?\"", output=b"2",
                             diagnostic=b"usage: command [-p] [-v | -V] NAME")
        self.command("command -v nosuch 2>/dev/null >/dev/full; printf '%s' \"$?\"",
                     output=b"1")

    def test_interactive_exec_failure_and_readonly_keep_the_shell(self):
        session = self.terminal()
        self.assertIn(b"nosuch: No such file", session.run(b"exec nosuch"))
        self.assertIn(b"x: readonly variable", session.run(b"readonly x=1; x=2 printf no"))
        self.assertIn(b"127|", session.run(b"exec nosuch 2>/dev/null; printf '%s|' $?"))
        # Signals are still handled by the shell: Ctrl-C cancels the typed line.
        session.send(b"printf typed\x03")
        session.read_until(b"slopsh$ ")
        self.assertIn(b"alive", session.run(b"printf alive"))
        session.send(b"exit 0\n")
        self.assertEqual(session.child.wait(timeout=5), 0)

    def test_set_operands(self):
        self.command("""printf '%s|' "$#" "$@"; set -- x 'y z'; printf '%s|' "$#" "$@"
set a b; printf '%s|' "$@"; set -- -x +y; printf '%s|' "$@"; set --; printf '%s' "$#"
""", "name", "1", "2", output=b"2|1|2|2|x|y z|a|b|-x|+y|0")
        # A function's `set` lasts until it returns; the caller's parameters come back.
        self.command("""f() { set -- in; printf '%s|' "$@"; g; printf '%s|' "$@"; }
g() { set -- deeper; }
f 1 2; printf '%s|' "$@"; set -- after; f; printf '%s' "$@" """, "name", "top",
                     output=b"in|in|top|in|in|after")
        # The values are copied: later commands cannot change them.
        self.command("""set -- "$@" "$(printf new)"; for a in 1; do :; done; printf '%s|' "$@" """,
                     "name", "old", output=b"old|new|")

    def test_set_listing(self):
        env = dict(self.env, **{"BAD-NAME": "skipped", "QUOTED": "it's"})
        result = self.run_shell("-c", "b=2 a='x y'; set", env=env)
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        self.assertEqual(result.stdout,
                         b"INHERITED='parent'\nOPTIND='1'\nPATH='" + str(self.work).encode() + b"'\n"
                         b"QUOTED='it'\\''s'\na='x y'\nb='2'\n")
        # The listing can be read back.
        (self.work / "listing").write_bytes(result.stdout)
        again = self.run_shell("-c", ". ./listing; set", env={})
        self.assertEqual(again.stdout, result.stdout)

    def test_set_errors(self):
        for text, status, message in (("set -q", 2, b"slopsh: -q: unknown option"),
                                      ("set +Q", 2, b"slopsh: +Q: unknown option"),
                                      ("set -o nosuch", 2, b"slopsh: nosuch: unknown option name"),
                                      ("set -a -o", 2, b"set: -o needs an option name"),
                                      ("set -oe errexit", 2, b"-o must end a group"),
                                      ("set +", 2, b"usage: set"),
                                      ("set -o vi", 2, b"vi editing is not implemented yet"),
                                      ("set -m", 1, b"slopsh: no job control")):
            with self.subTest(text=text):
                self.command(f"{text}; printf '%s' \"$?\"", output=str(status).encode(),
                             diagnostic=message)
        self.command("set() { :; }", status=1, diagnostic=b"special builtin cannot be redefined")

    def test_shift(self):
        self.command("""shift; printf '%s|' "$@"; shift 0; printf '%s|' "$#"; shift 2; printf '%s|' "$#"
f() { shift; printf '%s|' "$@"; }; set -- a b; f 1 2 3; printf '%s' "$@" """,
                     "name", "1", "2", "3", output=b"2|3|2|0|2|3|ab")

    def test_shift_errors(self):
        self.command("shift 3; printf '%s|%s' \"$?\" \"$#\"", "name", "1", "2", output=b"1|2",
                     diagnostic=b"shift: 3: there are only 2 positional parameters")
        for operand in ("x", "-1", "1 2", "''"):
            with self.subTest(operand=operand):
                self.command(f"shift {operand}; printf '%s|%s' \"$?\" \"$#\"", "name", "1",
                             output=b"2|1", diagnostic=b"usage: shift [0..]")

    def test_eval(self):
        self.command("""eval 'x=1; printf "%s|" "$x"' "\\"\\$x\\""; eval printf '%s\\|' a\\ b c
eval 'f() { printf function; }'; f; eval; printf '[%s]' "$?"; false; eval ''; printf '[%s]' "$?"
eval false; printf '[%s]' "$?"; for i in 1 2 3; do eval 'if [ $i = 2 ]; then break; fi'; printf $i; done
eval 'printf here
cat <<END
doc $x
END' >out; cat out; eval "exit 4"; printf no""",
                     status=4, output=b"1|1|a|b|c|function[0][0][1]1heredoc 1\n")

    def test_eval_errors(self):
        for text, message in (("if", b"slopsh: eval: "), ("printf 'a", b"slopsh: eval: unclosed quote"),
                              ("printf a |", b"slopsh: eval: ")):
            with self.subTest(text=text):
                self.command(f"trap 'printf trap' EXIT; eval \"{text}\"; printf no", status=2,
                             output=b"trap", diagnostic=message)

    def test_dot(self):
        (self.work / "lib").mkdir()
        (self.work / "lib" / "funcs.sl").write_bytes(
            b"# slopsh-version: 1\nlib=loaded\ngreet() { printf 'hi %s|' \"$1\"; }\n"
            b"printf '%s|' \"$#\" \"$@\"\nfalse\n")
        (self.work / "ret").write_bytes(b"r=1\nreturn 7\nr=2\n")
        (self.work / "empty").write_bytes(b"")
        (self.work / "inner").write_bytes(b"f() { return 3; }\nf\nprintf 'f %s|' \"$?\"\n")
        (self.work / "nested").write_bytes(b". ./ret\nprintf 'nested %s|' \"$?\"\n")
        self.command(f""". ./lib/funcs.sl; printf '%s|' "$?" "$lib"; greet you
. ./ret; printf '%s|%s|' "$?" "$r"; false; . ./empty; printf '%s|' "$?"
. ./inner; . ./nested; PATH="$PATH:{self.work}/lib" . funcs.sl""", "name", "p",
                     status=1, output=b"1|p|1|loaded|hi you|7|1|0|f 3|nested 7|1|p|")
        # Regression (PR #32 review): the file's first command sees the caller's $?.
        (self.work / "status").write_bytes(b"printf '%s|' \"$?\"\n")
        self.command(". ./status; false; . ./status; false; . ./empty; printf '%s' \"$?\"",
                     output=b"0|1|0")
        # Files with only comments or blank lines run no commands either: status 0.
        (self.work / "comments").write_bytes(b"# no commands\n\n  # more\n")
        (self.work / "blank").write_bytes(b"\n \n\t\n")
        self.command("false; . ./comments; printf '%s|' \"$?\"; false; . ./blank; printf '%s' \"$?\"",
                     output=b"0|0")
        # `return` in a . file inside a function ends only the file.
        self.command("""f() { . ./ret; printf 'in f %s|' "$?"; return 2; }; f; printf '%s' "$?" """,
                     output=b"in f 7|2")

    def test_dot_errors(self):
        (self.work / "bad").write_bytes(b"printf before\nfi\nprintf no\n")
        (self.work / "open").write_bytes(b"printf 'a\n")
        (self.work / "self").write_bytes(b". ./self\n")
        # Lookup and usage errors return a status and the script goes on; a syntax
        # error in the file ends a non-interactive shell with status 2.
        for text, status, output, message in (
                (". ./missing", 0, b"after 1", b"slopsh: .: ./missing: not found"),
                (". missing-in-path", 0, b"after 1", b".: missing-in-path: not found"),
                (". /", 0, b"after 1", b"slopsh: .: /: not found"),
                (".", 0, b"after 2", b"usage: . FILE"),
                (". a b", 0, b"after 2", b"usage: . FILE"),
                (". ./self", 0, b"after 1", b"slopsh: .: nested too deeply"),
                (". ./bad", 2, b"before", b"slopsh: ./bad:2:1: unexpected reserved word"),
                (". ./open", 2, b"", b"slopsh: ./open:1:8: unclosed quote")):
            with self.subTest(text=text):
                self.command(f"{text}; printf 'after %s' \"$?\"", status=status, output=output,
                             diagnostic=message)
        with self.subTest(". of an unreadable file fails"):
            if os.geteuid() == 0:
                self.skipTest("running as root, a mode-0 file is readable")
            (self.work / "secret").write_bytes(b"printf no\n")
            (self.work / "secret").chmod(0)
            self.command(". ./secret; printf '%s' \"$?\"", output=b"1",
                         diagnostic=b"slopsh: .: ./secret: not found")

    def test_return_outside_function_or_dot_file(self):
        self.command("return 3; printf '%s' \"$?\"", output=b"1",
                     diagnostic=b"return: not in a function or . file")

    def test_times(self):
        result = self.command("times; printf '%s' \"$?\"")
        self.assertRegex(result.stdout,
                         rb"\A(\d+m\d+\.\d{6}s \d+m\d+\.\d{6}s\n){2}0\Z")
        self.command("times x; printf '%s' \"$?\"", output=b"2", diagnostic=b"usage: times")

    def test_eval_and_dot_nesting_with_a_small_stack(self):
        def small_stack():
            resource.setrlimit(resource.RLIMIT_STACK, (1 << 20, 1 << 20))
        (self.work / "self").write_bytes(b". ./self\n")
        for text, message in (("s='eval \"$s\"'; eval \"$s\"", b"eval: nested too deeply"),
                              (". ./self", b".: nested too deeply"),
                              ("f() { . ./self; }; f", b".: nested too deeply")):
            with self.subTest(text=text):
                result = subprocess.run([SHELL, "-c", f"{text}; printf 'after %s' \"$?\""],
                                        cwd=self.work, env=self.env, capture_output=True,
                                        preexec_fn=small_stack, timeout=20)
                self.assertEqual((result.returncode, result.stdout), (0, b"after 1"), result)
                self.assertIn(message, result.stderr)

    def test_interactive_eval_and_dot_syntax_errors_keep_the_shell(self):
        (self.work / "bad").write_bytes(b"if\n")
        session = self.terminal()
        self.assertIn(b"slopsh: eval: ", session.run(b"eval if"))
        self.assertIn(b"2|", session.run(b"printf '%s|' $?"))
        self.assertIn(b"./bad:1:3:", session.run(b". ./bad"))
        self.assertIn(b"alive", session.run(b"printf alive"))
        session.send(b"exit 0\n")
        self.assertEqual(session.child.wait(timeout=5), 0)

    def test_set_errexit(self):
        # Exempt: conditions, `!`, non-final and-or members, and what they run.
        self.command("""set -e; if false; then :; fi; while false; do :; done; until true; do :; done
false || true; ! true; f() { false; printf in-f; }; f && printf ' ok'; if f; then :; fi
false && true; { false && true; }; for i in 1; do false && true; done; printf ' end'""",
                     output=b"in-f okin-f end")
        for text, status, message in (
                ("false", 1, None), ("(exit 3)", 3, None), ("f() { false; printf no; }; f", 1, None),
                ("x=$(false)", 1, None), ("x=$(false; printf y)", 1, None),
                ("false | false", 1, None), ("{ false; printf no; }", 1, None),
                ("if true; then false; fi", 1, None), ("printf a >/dev/null | (exit 4)", 4, None),
                ("eval false", 1, None), ("cat missing", 1, b"missing"),
                ("export bad-name", 2, b"invalid variable name")):
            with self.subTest(text=text):
                self.command(f"trap 'printf trap' EXIT; set -e; {text}; printf no", status=status,
                             output=b"trap", diagnostic=message)
        # Regression (PR #33 review): a compound command whose own redirection fails
        # did not run its body, so -e applies to it.
        for text in ("{ true; } >/dev/null/review", "if true; then :; fi </missing",
                     "for i in 1; do :; done >/dev/null/review"):
            with self.subTest(text=text):
                self.command(f"set -e; {text}; printf after", status=1, output=b"",
                             diagnostic=b"slopsh: redirect fd")
        # ... but a redirection that fails inside the body, where -e is ignored, does not.
        self.command("set -e; { true <missing || true; }; printf after", output=b"after",
                     diagnostic=b"redirect fd 0 (missing)")
        # A background list's status does not count; inside it, -e applies.
        self.command("set -e; { false; printf no; } & wait $!; printf '%s' $?", status=1)
        self.command("set -e; set +e; false; printf '%s' $?", output=b"1")

    def test_set_nounset(self):
        result = self.command("""set -u; x=; printf '[%s]' "$x" "${x}" "$#" "$?" "$0" "$-"; printf '<%s>' "$@" """,
                              "name")
        self.assertEqual(result.stdout, b"[][][0][0][name][u]<>")
        for text, name in (("printf %s \"$unset\"", b"unset"), ("printf %s ${unset}", b"unset"),
                           ("printf %s \"$1\"", b"1"), ("printf %s \"$!\"", b"!"),
                           (": <<END\n$unset\nEND", b"unset"), ("x=$unset", b"unset"),
                           ("for i in $unset; do :; done", b"unset"), (": >$unset", b"unset")):
            with self.subTest(text=text):
                self.command(f"trap 'printf trap' EXIT\nset -u\n{text}\nprintf no", status=1,
                             output=b"trap", diagnostic=b"slopsh: " + name + b": parameter not set")
        # Regression (PR #33 review): the error in a loop condition gives the status.
        for loop in ("while", "until"):
            with self.subTest(loop=loop):
                self.command(f'set -u; {loop} test "$missing"; do :; done; printf after',
                             status=1, output=b"", diagnostic=b"missing: parameter not set")
        self.command("f() { while return 3; do :; done; }; f; printf '%s|' $?\n"
                     "g() { until return 4; do :; done; }; g; printf '%s' $?", output=b"3|4")
        # Deviation (D-036): a program's redirections and prefix assignments are
        # expanded in its own process, so the error fails only that command.
        self.command("set -u; printf a >$unset; printf '%s|' $?; x=$unset env; printf '%s' $?",
                     output=b"1|1", diagnostic=b"slopsh: unset: parameter not set")

    def test_set_xtrace(self):
        result = self.run_shell("-c", """set -x; x=1 printf '%s\\n' 'a b' "it's" ''; y=2; :
f() { printf in-f >/dev/null; }; f; printf a | cat >/dev/null; PS4='> '; true; set +x; printf off""")
        self.assertEqual((result.returncode, result.stdout), (0, b"a b\nit's\n\noff"))
        lines = result.stderr.decode().splitlines()
        self.assertEqual(lines[:5], ["+ x=1 printf '%s\\n' 'a b' 'it'\\''s' ''", "+ y=2", "+ :",
                                     "+ f", "+ printf in-f"])
        self.assertEqual(sorted(lines[5:7]), ["+ cat", "+ printf a"])
        self.assertEqual(lines[7:], ["+ PS4='> '", "> true", "> set +x"])

    def test_set_xtrace_lines_from_pipeline_stages_do_not_mix(self):
        # Regression (PR #33 review): stages trace at the same time; each trace line
        # is one write, so no line is ever made of pieces of two.
        pipelines = [" | ".join(f": stage{j}-{i}-{'x' * 40}" for j in range(10))
                     for i in range(20)]
        result = self.run_shell("-c", "set -x; " + "; ".join(pipelines))
        self.assertEqual(result.returncode, 0)
        expected = sorted(f"+ : stage{j}-{i}-{'x' * 40}" for i in range(20) for j in range(10))
        self.assertEqual(sorted(result.stderr.decode().splitlines()), expected)

    def test_set_noglob_noclobber_allexport_pipefail(self):
        self.make_files("g", "a1", "a2")
        self.command("""cd g; set -f; printf '%s|' a*; set +f; printf '%s|' a*""",
                     output=b"a*|a1|a2|")
        self.command("""set -C; printf a >f; printf b >f; printf '%s|' "$?"; printf c >>f
printf d >|f; printf e >/dev/null; printf '%s|' "$?"; cat f; set +C; printf g >f; cat f""",
                     output=b"1|0|dg", diagnostic=b"slopsh: redirect fd 1 (f): File exists")
        self.command("""set -a; v=1; f() { local l=2; env | slopbox grep -c l=2; }; f
for i in x; do :; done; env | slopbox grep -c i=x; set +a; w=3; env | slopbox grep -c w=3; :""",
                     output=b"1\n1\n0\n")
        self.command("""set -o pipefail; false | true; printf '%s|' "$?"; (exit 3) | (exit 4) | true
printf '%s|' "$?"; true | true; printf '%s|' "$?"; ! false | true; printf '%s|' "$?"
set +o pipefail; false | true; printf '%s' "$?" """, output=b"1|4|0|0|0")

    def test_set_verbose_and_noexec(self):
        (self.work / "verbose").write_bytes(b"set -v\nprintf a\n# note\nset +v\nprintf b\n")
        result = self.run_shell("verbose")
        self.assertEqual((result.returncode, result.stdout, result.stderr),
                         (0, b"ab", b"printf a\n# note\nset +v\n"))
        # -n reads the rest without running it, but still reports syntax errors.
        (self.work / "noexec").write_bytes(b"printf a\nset -n\nprintf no\nset +n\nprintf no\n")
        result = self.run_shell("noexec")
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"a", b""))
        (self.work / "bad").write_bytes(b"set -n\nprintf no\nfi\n")
        result = self.run_shell("bad")
        self.assertEqual((result.returncode, result.stdout), (2, b""))
        self.assertIn(b"bad:3:1: unexpected reserved word", result.stderr)

    def test_set_option_listing_and_dash(self):
        self.command("set -o errexit -o pipefail; set -o", output=(
            b"allexport   off\nerrexit     on\nignoreeof   off\nmonitor     off\n"
            b"noclobber   off\nnoexec      off\nnoglob      off\nnolog       off\n"
            b"notify      off\nnounset     off\npipefail    on\nverbose     off\n"
            b"vi          off\nxtrace      off\n"))
        # `set +o` can be read back to restore the options.
        self.command("""set -Cu -o nolog; set +o >saved; set +Cu +o nolog; printf '%s|' "$-"
. ./saved; printf '%s|' "$-"; set -o | slopbox grep nolog""", output=b"|Cu|nolog       on\n")
        self.command("""set -abCefhnuvx +n +v +x; printf '%s|' "$-"; set +abCefhu; printf '[%s]|' "$-"
set -vx -- a; set -; printf '%s|%s' "$-" "$@" """, output=b"abCefhu|[]||a", diagnostic=b"+ set -")

    def test_invocation_options(self):
        for args, status, output in ((["-e", "-c", "false; printf no"], 1, b""),
                                     (["-ec", "false; printf no"], 1, b""),
                                     (["-o", "pipefail", "-c", "false | true; printf $?"], 0, b"1"),
                                     (["-eu", "+e", "-c", "printf $-"], 0, b"u"),
                                     (["-c", "printf '%s|' \"$0\" \"$@\" \"$-\"", "-e", "+x"], 0,
                                      b"-e|+x||")):
            with self.subTest(args=args):
                result = self.run_shell(*args)
                self.assertEqual((result.returncode, result.stdout, result.stderr),
                                 (status, output, b""))
        (self.work / "script").write_bytes(b"printf '%s|' \"$-\" \"$@\"\nfalse\nprintf no\n")
        result = self.run_shell("-ex", "script", "-a")
        self.assertEqual((result.returncode, result.stdout), (1, b"ex|-a|"))
        self.assertEqual(result.stderr, b"+ printf '%s|' ex -a\n+ false\n")
        # A shebang line passes one option to the shell.
        (self.work / "shebang").write_bytes(f"#!{SHELL} -e\nfalse\nprintf no\n".encode())
        (self.work / "shebang").chmod(0o755)
        result = self.run_shell("-c", "./shebang; printf '%s' $?")
        self.assertEqual(result.stdout, b"1")

    def test_invocation_option_errors(self):
        for args, message in ((["-q"], b"slopsh: -q: unknown option"),
                              (["-o"], b"usage: slopsh"), (["-o", "nosuch", "-c", ":"],
                                                           b"nosuch: unknown option name"),
                              (["-c"], b"usage: slopsh"), (["-o", "vi", "-c", ":"],
                                                           b"vi editing is not implemented"),
                              (["-"], b"usage: slopsh")):
            with self.subTest(args=args):
                result = self.run_shell(*args)
                self.assertEqual((result.returncode, result.stdout), (2, b""), result)
                self.assertIn(message, result.stderr)

    def test_interactive_options(self):
        self.fifo()
        session = self.terminal()
        self.assertIn(b"[mi]", session.run(b"printf '[%s]' \"$-\""))
        # set +m: no job control, commands stay in the shell's group; set -m: back.
        self.assertIn(b"fg: no job control", session.run(b"set +m; fg"))
        self.assertIn(b"[i]", session.run(b"printf '[%s]' \"$-\""))
        self.assertIn(b"[mi]", session.run(b"set -m; printf '[%s]' \"$-\""))
        # set -b: a job that ends while the shell waits at the prompt is reported then.
        session.run(b"set -b; cat fifo >/dev/null &")
        self.end_fifo()
        self.assertIn(b"Done", session.read_until(b"slopsh$ "))
        # -n is ignored, -u reports and the shell keeps running.
        self.assertIn(b"ran", session.run(b"set -n; printf ran"))
        self.assertIn(b"x: parameter not set", session.run(b"set -u; printf %s \"$x\""))
        self.assertIn(b"1|", session.run(b"printf '%s|' $?"))
        session.run(b"set +u")
        # ignoreeof: Ctrl-D does not leave.
        session.run(b"set -o ignoreeof")
        session.send(b"\x04")
        self.assertIn(b'use "exit" to leave the shell', session.read_until(b"slopsh$ "))
        # pipefail with job control; then -e ends the interactive shell too.
        self.assertIn(b"1|", session.run(b"set -o pipefail; false | true; printf '%s|' $?"))
        session.send(b"set -e; false\n")
        self.assertEqual(session.child.wait(timeout=5), 1)

    def test_parameter_defaults_and_alternatives(self):
        result = self.run_shell("-c", """e=; s=s; printf '[%s]' "${u:-d}" "${u-d}" "${e:-d}" "${e-d}" "${s:-d}" "${s-d}"
printf '[%s]' "${u:+a}" "${u+a}" "${e:+a}" "${e+a}" "${s:+a}" "${s+a}"
printf '[%s]' ${u:-"a b"} "${u:-'q'}" ${u:-'q'} "${u:-\\}}" "${u:-a}b}" "${u:-$s$(printf c)}"
printf '[%s]' "${3:-three}" "${1:-one}" "${@:-none}" "${*:+all}" "${#:-x}" """, "name", "p1")
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        self.assertEqual(result.stdout, b"[d][d][d][][s][s][][][][a][a][a]"
                                        b"[a b]['q'][q][}][ab}][sc][three][p1][p1][all][1]")
        # Only the word that is needed is expanded.
        self.command("""s=1; printf '%s' "${s:-$(printf no >&2)}" "${u:+$(printf no >&2)}" """,
                     output=b"1")
        # A word spans lines and holds spaces and operators.
        self.command("""printf '[%s]' "${u:-a
b; c | d}" """, output=b"[a\nb; c | d]")

    def test_parameter_assign_and_error(self):
        self.command("""printf '[%s]' "${a:=x y}" "$a" "${a:=z}"; e=; printf '[%s]' "${e:=w}" "$e"
${b:=one} 2>/dev/null; printf '[%s]' "$b"; : "${c=}"; printf '[%s]' "${c-unset}" """,
                     output=b"[x y][x y][x y][w][w][one][]")
        self.command("""s=1; printf '[%s]' "${s:?no}" "${s?no}"; e=; printf '[%s]' "${e?no}" """,
                     output=b"[1][1][]")
        for text, message in (("${u:?}", b"slopsh: u: parameter null or not set"),
                              ("${u?}", b"slopsh: u: parameter null or not set"),
                              ("${e:?custom $s}", b"slopsh: e: custom set"),
                              ("${5:=x}", b"slopsh: 5: cannot assign in this way"),
                              ("${!:=x}", b"slopsh: !: cannot assign in this way"),
                              ("${r:=x}", b"slopsh: r: readonly variable")):
            with self.subTest(text=text):
                self.command(f"trap 'printf trap' EXIT; s=set; e=; readonly r; printf %s \"{text}\"; printf no",
                             status=1, output=b"trap", diagnostic=message)
        # An interactive shell reports and continues.
        session = self.terminal()
        self.assertIn(b"slopsh: u: gone", session.run(b"printf %s \"${u:?gone}\""))
        self.assertIn(b"alive", session.run(b"printf alive"))

    def test_parameter_length_and_patterns(self):
        self.command("""x=hello; e=; printf '[%s]' "${#x}" "${#e}" "${#u}" "${#}" "${#1}" "${#@}" "${#*}"
printf '[%s]' "${#z}"; z=żółć; printf '[%s]' "${#z}" """, "name", "abc", "d",
                     output=b"[5][0][0][2][3][2][2][0][8]")
        # Pattern characters act only where written; an expanded value such as $p is
        # literal, as in globs and `case` (D-027, D-037).
        self.command("""f=/a/b.tar.gz; p='*.'
printf '[%s]' "${f%.*}" "${f%%.*}" "${f#*/}" "${f##*/}" "${f%"*"}" "${f#$f}" "${f%x}"
printf '[%s]' "${f#$p}" "${f#"$p"}" ${f##*[/]} "${f%.[gt]z}" "${f%'.gz'}" "${u%x}" "${f#}"
printf '[%s]' "${1#?}" "${@%?}" """, "name", "abc", "de",
                     output=b"[/a/b.tar][/a/b][a/b.tar.gz][b.tar.gz][/a/b.tar.gz][][/a/b.tar.gz]"
                     b"[/a/b.tar.gz][/a/b.tar.gz][b.tar.gz][/a/b.tar][/a/b.tar][][/a/b.tar.gz]"
                     b"[bc][abc d]")

    def test_parameter_operators_with_nounset(self):
        self.command("""set -u; printf '[%s]' "${u:-d}" "${u-d}" "${u+a}" "${u:=v}" "$u" "${1:-p}" """,
                     output=b"[d][d][][v][v][p]")
        for text in ("${#n}", "${n%x}", "${n#x}", "${2#x}"):
            with self.subTest(text=text):
                self.command(f"set -u; printf %s \"{text}\"; printf no", status=1, output=b"",
                             diagnostic=b"parameter not set")

    def test_parameter_operator_syntax_errors(self):
        for text, message, incomplete in (("${x!}", b"expected '}' after parameter", False),
                                          ("${x:x}", b"expected '}' after parameter", False),
                                          ("${x:%y}", b"expected '}' after parameter", False),
                                          ("${=x}", b"unsupported parameter", False),
                                          ("${#x:-y}", b"expected '}' after parameter", False),
                                          ("${x:-$(}", b"slopsh: -c:1:", True),
                                          ("${x:-'a}", b"unclosed quote", True),
                                          ("${x:-a", b"expected '}' to end ${", True)):
            with self.subTest(text=text):
                self.command(f"printf unexpected; printf %s {text}", status=2, output=b"",
                             diagnostic=message)

    def test_parameter_nesting_limit_with_a_small_stack(self):
        # Regression (PR #34 review): nested ${...} words had no depth limit; spread
        # over lines, 9,000 levels overflowed a 1 MiB stack (status 139).
        def small_stack():
            resource.setrlimit(resource.RLIMIT_STACK, (1 << 20, 1 << 20))

        def run(depth, separator):
            text = "printf %s " + ("${x:-" + separator) * depth + "y" + "}" * depth
            return subprocess.run([SHELL, "-c", text], cwd=self.work, env=self.env,
                                  capture_output=True, preexec_fn=small_stack, timeout=20)

        result = run(100, "")
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"y", b""))
        for depth, separator in ((101, ""), (9000, "\n")):
            with self.subTest(depth=depth):
                result = run(depth, separator)
                self.assertEqual((result.returncode, result.stdout), (2, b""), result.stderr[:200])
                self.assertIn(b"expansions nested too deeply", result.stderr)

    def test_parameter_operators_in_here_documents_and_case(self):
        self.command("""x=val; cat <<END
${u:-def} ${x#v} ${#x} ${u:-'q'} "${u:-dq}"
END
case abc in ${x%l}*) printf no;; ${u:-a}*) printf match;; esac""",
                     output=b"def al 3 'q' \"dq\"\nmatch")

    def test_tilde_expansion(self):
        home = str(self.work / "home")
        (self.work / "home").mkdir()
        env = dict(self.env, HOME=home)
        result = self.run_shell("-c", """printf '[%s]' ~ ~/d "~" \\~ '~' x~ a=~ ~"/q" "${u:-~}" ${u:-~/z}
v=~/p:~/q:x~; printf '[%s]' "$v"; w=~; printf '[%s]' "$w"; for i in ~; do printf '[%s]' "$i"; done
case ~ in "$HOME") printf '[case]';; esac; printf x >~/../tilde-file; printf '[%s]' ~nosuchuser*
HOME=/elsewhere; printf '[%s]' ~""", env=env)
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        h = home.encode()
        self.assertEqual(result.stdout,
                         b"[" + h + b"][" + h + b"/d][~][~][~][x~][a=~][~/q][~][" + h + b"/z]"
                         b"[" + h + b"/p:" + h + b"/q:x~][" + h + b"][" + h + b"][case]"
                         b"[~nosuchuser*][/elsewhere]")
        self.assertTrue((self.work / "tilde-file").exists())
        # ~NAME from /etc/passwd (the host's, read the same way Slopinux will).
        import pwd
        entry = next((e for e in pwd.getpwall() if e.pw_dir and "/" in e.pw_dir), None)
        if entry is not None:
            self.command(f"printf '%s' ~{entry.pw_name}/x", output=f"{entry.pw_dir}/x".encode())
            if len(entry.pw_name) > 1:
                split = f"~{entry.pw_name[:1]}\\\n{entry.pw_name[1:]}/x"
                self.command(f"printf '%s' {split}", output=f"{entry.pw_dir}/x".encode())
        # Regression (PR #34 review): only the first '=' of an assignment starts a
        # tilde-prefix; later ones are part of the value.
        result = self.run_shell("-c", "x=a=~/bin; y=a:~/bin; z=~=~; printf '[%s]' \"$x\" \"$y\" \"$z\"",
                                env=env)
        # (In z=~=~ the prefix "~=~" names no user: the word stays.)
        self.assertEqual(result.stdout, b"[a=~/bin][a:" + h + b"/bin][~=~]")
        # Regression (PR #34 review): a removed backslash-newline does not change
        # where a tilde-prefix may start.
        result = self.run_shell("-c", "x=\\\n~/bin; y=a:\\\n~/c; printf '[%s]' \"$x\" \"$y\" \\\n~/w",
                                env=env)
        self.assertEqual(result.stdout, b"[" + h + b"/bin][a:" + h + b"/c][" + h + b"/w]")
        # ... nor inside the prefix: it does not quote it (second PR #34 review).
        result = self.run_shell("-c", "x=~\\\n/bin; printf '[%s]' \"$x\" ~\\\n/w", env=env)
        self.assertEqual(result.stdout, b"[" + h + b"/bin][" + h + b"/w]")
        # With HOME unset, ~ stays.
        self.command("printf '[%s]' ~ ~/a", output=b"[~][~/a]")

    def test_arithmetic(self):
        self.command("""printf '[%s]' $((1+2*3)) $(( (1+2)*3 )) $((7/2)) $((-7/2)) $((-7%3)) $((7%-3))
printf '[%s]' $((010)) $((0x1F)) $((0X1f)) $((1<<62)) $((-8>>1)) $((~0)) $((!5)) $((!0))
printf '[%s]' $((3>2)) $((2>=3)) $((1<2)) $((2<=1)) $((1==1)) $((1!=1)) $((5&3)) $((5|3)) $((5^3))
printf '[%s]' $((1?2:3)) $((0?2:3)) $((0?1:0?5:6)) $((1&&2)) $((0||0)) $((- -3)) $((+4)) $((1 - -1))
printf '[%s]' $(( )) $((-9223372036854775807-1)) $((0x7fffffffffffffff)) $((-9223372036854775807 % -1))""",
                     output=b"[7][9][3][-3][-1][1][8][31][31][4611686018427387904][-4][-1][0][1]"
                     b"[1][0][1][0][1][0][1][7][6][2][3][6][1][0][3][4][2]"
                     b"[0][-9223372036854775808][9223372036854775807][0]")

    def test_arithmetic_variables_and_assignments(self):
        self.command("""x=5; e=; s=' -7 '; printf '[%s]' $((x)) $((x*2)) $(($x+1)) $((e+1)) $((u+1)) $((s+1))
printf '[%s]' $((x+=3)) "$x" $((x-=1)) $((x*=2)) $((x/=3)) $((x%=3)) $((x<<=4)) $((x>>=2))
printf '[%s]' $((x&=12)) $((x|=1)) $((x^=3)) $((y=z=4)) "$y$z" $((n=0x10)) "$n" $((m=010))""",
                     output=b"[5][10][6][1][1][-6][8][8][7][14][4][1][16][4][4][5][6][4][44][16][16][8]")
        # Expanded first as in double quotes: parameters, $(...), nested $((...)), quotes.
        result = self.run_shell("-c", """p='1 + 1'; printf '[%s]' $(($p*2)) "$((1+1))" $(("1"+2)) $(($(printf 3)+1))
printf '[%s]' $((${u:-4}+1)) $(($((2*3))+1)) $(($1*$#)) $(( 2 * ( 3 + 4 ) ))""", "name", "7")
        self.assertEqual((result.returncode, result.stdout, result.stderr),
                         (0, b"[3][2][3][4][5][7][7][14]", b""))
        # Regression (PR #35 review): the lowest 64-bit value goes through a variable.
        self.command("""x=$((-9223372036854775807 - 1)); y=' -9223372036854775808 '
printf '[%s]' "$((x))" "$((y + 1))" "$((-(x + 1)))" """,
                     output=b"[-9223372036854775808][-9223372036854775807][9223372036854775807]")
        self.command("x=9223372036854775808; printf %s $((x)); printf no", status=1,
                     diagnostic=b"x: not a number")
        # Regression (PR #35 review): also written out, as $(($x)) produces it.
        self.command("""x=$((-9223372036854775807 - 1))
printf '[%s]' "$(($x))" "$((-9223372036854775808))" "$(( - 9223372036854775808 + 1))" """,
                     output=b"[-9223372036854775808][-9223372036854775808][-9223372036854775807]")
        for text, message in (("$((9223372036854775808))", b"invalid number"),
                              ("$((-(-9223372036854775808)))", b"overflow"),
                              ("$((- -9223372036854775808))", b"overflow")):
            with self.subTest(text=text):
                self.command(f"printf %s {text}; printf no", status=1, diagnostic=message)
        # The branch not taken is not evaluated: no errors, no assignments.
        self.command("""printf '[%s]' $((0&&1/0)) $((1||1/0)) $((0?1/0:4)) $((1?4:(a=9))) "${a-unset}"
printf '[%s]' $((0&&(b=1))) "${b-unset}" $((1&&(c=2))) "$c" """,
                     output=b"[0][1][4][4][unset][0][unset][1][2]")

    def test_arithmetic_errors(self):
        for text, message in (("$((1/0))", b"$((1/0)): division by zero"),
                              ("$((5%0))", b"division by zero"),
                              ("$((9223372036854775807+1))", b"overflow"),
                              ("$((-9223372036854775807-2))", b"overflow"),
                              ("$((3037000500*3037000500))", b"overflow"),
                              ("$((-(-9223372036854775807-1)))", b"overflow"),
                              ("$(((-9223372036854775807-1)/-1))", b"overflow"),
                              ("$((1<<63))", b"overflow"), ("$((1<<64))", b"shift count out of range"),
                              ("$((1>>-1))", b"shift count out of range"),
                              ("$((99999999999999999999))", b"invalid number"),
                              ("$((08))", b"invalid number"), ("$((12abc))", b"invalid number"),
                              ("$((x))", b"x: not a number"), ("$((y+1))", b"y: not a number"),
                              ("$((1+))", b"expression ends early"), ("$((2**3))", b"expected a number"),
                              ("$((n++))", b"++ and -- are not supported"),
                              ("$((--x))", b"++ and -- are not supported"),
                              ("$((1,2))", b"unexpected text after the expression"),
                              ("$((1 2))", b"unexpected text after the expression"),
                              ("$(((1))", b"slopsh: -c:"), ("$((1?2))", b"expected ':'"),
                              ("$((3=1))", b"unexpected text"), ("$((r=2))", b"r: readonly variable"),
                              ("$((" + "(" * 201 + "1" + ")" * 201 + "))", b"nested too deeply")):
            with self.subTest(text=text):
                status = 2 if text == "$(((1))" else 1
                self.command(f"trap 'printf trap' EXIT; x=abc; y=1.5; readonly r=1; printf %s {text}; printf no",
                             status=status, output=b"trap" if status == 1 else b"", diagnostic=message)
        self.command("set -u; printf %s $((u+1)); printf no", status=1,
                     diagnostic=b"$((u+1)): u: parameter not set")
        # An interactive shell reports and continues.
        session = self.terminal()
        self.assertIn(b"division by zero", session.run(b"printf %s $((1/0))"))
        self.assertIn(b"3", session.run(b"printf %s $((1+2))"))

    def test_arithmetic_nesting_with_a_small_stack(self):
        # $((...)) shares the 100-level budget of ${...} (PR #34 review), so deep
        # nesting spread over lines cannot overflow a 1 MiB stack.
        def small_stack():
            resource.setrlimit(resource.RLIMIT_STACK, (1 << 20, 1 << 20))

        for depth, separator, expected in ((50, "", 0), (101, "", 2), (9000, "\n", 2)):
            with self.subTest(depth=depth):
                text = "printf %s " + ("$((" + separator) * depth + "1" + "))" * depth
                result = subprocess.run([SHELL, "-c", text], cwd=self.work, env=self.env,
                                        capture_output=True, preexec_fn=small_stack, timeout=20)
                self.assertEqual(result.returncode, expected, result.stderr[:200])
                if expected:
                    self.assertIn(b"expansions nested too deeply", result.stderr)
                else:
                    self.assertEqual(result.stdout, b"1")

    def test_arithmetic_in_other_contexts(self):
        self.command("""i=0; while [ $i -lt 3 ]; do printf $i; i=$((i+1)); done
cat <<END
$((6*7)) $((i))
END
case $((2+2)) in 4) printf four;; esac; printf '%s' "${u:-$((5+5))}" >out; cat out
for n in $((1)) $((2)); do printf $n; done""", output=b"01242 3\nfour1012")
        # $(( always starts arithmetic; $( ( ... ) ) is a command substitution of a subshell.
        self.command("printf '[%s]' \"$( (printf sub) )\"", output=b"[sub]")

    def test_read(self):
        self.command("""read a b c; printf '[%s]' "$a" "$b" "$c"; read d; printf '[%s]' "$d"
read e f; printf '[%s]' "$e" "$f"; read -r g h; printf '[%s]' "$g" "$h"; read -d : i; read j
printf '[%s]' "$i" "$j"; read k; printf '[%s|%s]' "$?" "$k"; read l; printf '[%s|%s]' "$?" "$l" """,
                     data=b"  one  two three four  \nx\\ y \\\nz\n\t\ta\\\tb\n"
                          b"p\\ q r\\\nx y:rest\npartial",
                     output=b"[one][two][three four][x y z][a\tb][][p\\][q r\\][x y][rest]"
                     b"[1|partial][1|]")
        # Byte by byte: a later command still reads the rest; NUL bytes are dropped.
        self.command("read a; cat; printf '[%s]' \"$a\"", data=b"fi\0rst\nsecond\n",
                     output=b"second\n[first]")
        # Regression (PR #36 review): after a backslash, a newline is still a
        # continuation (also with -d) and a NUL is still dropped; an escaped
        # delimiter is kept.
        self.command("read -d : v; printf '[%s]' \"$v\"", data=b"a\\\nb:", output=b"[ab]")
        self.command("read v; printf '[%s]' \"$v\"", data=b"a\\\0b\n", output=b"[ab]")
        self.command("read -d : v; printf '[%s]' \"$v\"", data=b"a\\:b:", output=b"[a:b]")
        # Regression (PR #36 review): a line that fills the buffer to its last byte
        # still gets its terminator (1 MiB limit, 1,048,575 bytes of text).
        self.command('read -r v; printf "%s|" "${#v}" "$?"', data=b"a" * 1048575 + b"\n",
                     output=b"1048575|0|")
        self.command("read -r v; printf '%s' \"$?\"", data=b"a" * 1048576 + b"\n",
                     output=b"2", diagnostic=b"read: line too long")
        # Prefix assignment, redirection and a function's local.
        self.command("""printf 'from file\\n' >in; read -r v <in; printf '[%s]' "$v"
f() { local w; read w; printf '[%s]' "$w"; }; f; printf '[%s]' "${w-unset}" """,
                     data=b"typed\n", output=b"[from file][typed][unset]")

    def test_read_errors(self):
        for text, message in (("read", b"usage: read"), ("read -x a", b"usage: read"),
                              ("read -d ab a", b"usage: read"), ("read 1x", b"1x: invalid variable name"),
                              ("readonly r; read r", b"r: readonly variable"),
                              ("read a <&-", b"slopsh: read: Bad file descriptor")):
            with self.subTest(text=text):
                self.command(f"{text}; printf '%s' \"$?\"", data=b"v\n", output=b"2",
                             diagnostic=message)
        session = self.terminal()
        session.send(b": >started; read x; printf after\n")
        self.wait_for((self.work / "started").exists, "the line before `read`")
        self.wait_for(lambda: asleep(session.child.pid), "`read` to block")
        session.send(b"\x03")
        self.assertNotIn(b"after", session.read_until(b"slopsh$ ").split(b"^C")[-1])
        self.assertIn(b"130|", session.run(b"printf '%s|' $?"))

    def test_read_interrupted_after_a_backslash(self):
        # Regression (PR #36 review): with the terminal sending bytes at once (no
        # line editing) and signals on, Ctrl-C cancels `read` with status 130 also
        # while it waits for the byte after a backslash.
        session = self.terminal()

        def byte_at_a_time():
            # The modes belong to the shell's side of the pseudo-terminal; job control
            # puts the shell's own modes back after each foreground program.
            tty = os.open(os.readlink(f"/proc/{session.child.pid}/fd/0"),
                          os.O_RDWR | os.O_NOCTTY)
            try:
                modes = termios.tcgetattr(tty)
                modes[3] &= ~termios.ICANON
                modes[6][termios.VMIN] = 1
                modes[6][termios.VTIME] = 0
                termios.tcsetattr(tty, termios.TCSANOW, modes)
                self.assertFalse(termios.tcgetattr(tty)[3] & termios.ICANON)
            finally:
                os.close(tty)

        def taken():
            tty = os.open(f"/proc/{session.child.pid}/fd/0", os.O_RDWR | os.O_NOCTTY)
            try:
                waiting = fcntl.ioctl(tty, termios.FIONREAD, struct.pack("i", 0))
            finally:
                os.close(tty)
            return struct.unpack("i", waiting)[0] == 0

        for typed in (b"a", b"a\\"):
            with self.subTest(typed=typed):
                byte_at_a_time()
                started = self.work / f"started{len(typed)}"
                session.send(b": >%s; read v; printf after\n" % started.name.encode())
                self.wait_for(started.exists, "the line before `read`")
                self.wait_for(lambda: asleep(session.child.pid), "`read` to block")
                session.read_until(b"after^J")
                session.send(typed)
                session.read_until(typed)
                self.wait_for(lambda: taken() and asleep(session.child.pid),
                              "`read` to take the bytes and block again")
                session.send(b"\x03")
                session.read_until(b"slopsh$ ")
                self.assertIn(b"[130]", session.run(b"printf '[%s]' $?"))

    def test_umask(self):
        self.command("""umask 022; umask; umask -S; umask 027; umask; umask -S; umask u=rwx,g=rx,o=
umask; umask g+w; umask; umask a-x; umask; umask o=u; umask; umask -- 0; umask; umask =; umask
umask 077; printf x >new""",
                     output=b"0022\nu=rwx,g=rx,o=rx\n0027\nu=rwx,g=rx,o=\n0027\n0007\n0117\n"
                            b"0111\n0000\n0777\n")
        self.assertEqual((self.work / "new").stat().st_mode & 0o777, 0o600)

    def test_umask_errors(self):
        for text, status, message in (("umask 8", 1, b"umask: 8: invalid mask"),
                                      ("umask 1000", 1, b"umask: 1000: invalid mask"),
                                      ("umask x+q", 1, b"umask: x+q: invalid mode"),
                                      ("umask u", 1, b"umask: u: invalid mode"),
                                      ("umask 1 2", 2, b"usage: umask"),
                                      ("umask -x", 2, b"usage: umask")):
            with self.subTest(text=text):
                self.command(f"umask 022; {text}; printf '%s|' \"$?\"; umask", output=f"{status}|0022\n".encode(),
                             diagnostic=message)

    def test_getopts(self):
        self.command("""printf '%s|' "$OPTIND"
while getopts ab:f: o; do printf '[%s|%s]' "$o" "${OPTARG-unset}"; done
printf '{%s}' "$OPTIND"; shift $((OPTIND - 1)); printf '<%s>' "$@" """,
                     "name", "-a", "-bc", "-f", "file", "arg", "-z",
                     output=b"1|[a|unset][b|c][f|file]{5}<arg><-z>")
        self.command("""getopts ab o -a -- -b; printf '%s|' "$o"; getopts ab o -a -- -b
printf '%s|%s|%s|' "$?" "$o" "$OPTIND"; OPTIND=1; getopts ab o -ba; getopts ab o -ba
printf '%s%s|' "$o" "$OPTIND"; OPTIND=1; getopts ab o x; printf '%s|%s|%s' "$?" "$o" "$OPTIND" """,
                     output=b"a|1|?|3|a2|1|?|1")
        # Regression (PR #36 review): assigning OPTIND starts over even when the value
        # does not change, and a remembered place in -ab is not used for another word.
        self.command("""getopts ab o -ab; printf '%s%s|' "$o" "$OPTIND"; OPTIND=1; getopts ab o -ab
printf '%s%s|' "$o" "$OPTIND"; getopts ab o -c; printf '%s%s' "$o" "$OPTIND" """,
                     output=b"a1|a1|?2", diagnostic=b"illegal option -- c")
        # A leading ':' silences errors and reports them through NAME and OPTARG.
        self.command("""getopts :a o -z; printf '[%s|%s|%s]' "$?" "$o" "$OPTARG"; OPTIND=1
getopts :a: o -a; printf '[%s|%s|%s]' "$?" "$o" "$OPTARG" """,
                     output=b"[0|?|z][0|:|a]")

    def test_getopts_errors(self):
        self.command("""getopts a o -z; printf '[%s|%s|%s]' "$?" "$o" "${OPTARG-unset}"; OPTIND=1
getopts a: o -a; printf '[%s|%s]' "$?" "$o" """, output=b"[0|?|unset][0|?]",
                     diagnostic=b"getopts: illegal option -- z")
        for text, message in (("getopts a", b"usage: getopts"), ("getopts a 1x", b"invalid variable name"),
                              ("OPTIND=x; getopts a o -a", b"OPTIND: invalid value"),
                              ("OPTIND=0; getopts a o -a", b"OPTIND: invalid value"),
                              ("readonly o; getopts a o -a", b"o: readonly variable")):
            with self.subTest(text=text):
                self.command(f"{text}; printf '%s' \"$?\"", output=b"2", diagnostic=message)

    def test_posix_script(self):
        # The script run in QEMU for criterion 10 (tests/slopsh/posix.sl); here its
        # #! options are passed by hand. Expected output as in slopinit's selftest.
        for name in ("grep",):
            (self.work / name).symlink_to(BOX)
        result = self.run_shell("-eu", str(ROOT / "tests" / "slopsh" / "posix.sl"),
                                env=dict(self.env, TMPDIR=str(self.work)))
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        self.assertEqual(result.stdout,
                         b"2:two words|eval:three|GREETING=prefix|default:5|set-once|"
                         b"name.tar.gz:/archive/name|2|/home/slop/bin|command|0027|"
                         b"first+rest of line|a|bvalue|dot-missing|dot|set-eu|\n")

    def test_interactive_shell_ignores_sigterm_and_sigquit(self):
        session = self.terminal()
        session.child.send_signal(signal.SIGTERM)
        session.child.send_signal(signal.SIGQUIT)
        self.assertIn(b"alive", session.run(b"printf alive"))
        # Trapped, they run their action instead.
        session.run(b"trap 'printf got-term' TERM")
        session.child.send_signal(signal.SIGTERM)
        self.assertIn(b"got-term", session.run(b""))
        session.send(b"exit 0\n")
        self.assertEqual(session.child.wait(timeout=5), 0)

# The three 1 MiB-stack tests D-149 leaves out of the unoptimised slopcc build
# (SLOPSH_SLOPCC_LEFT_OUT in slopcc-build/rules.mk); no other test may be left out, and only on
# the plain and UBSan runs of that build (build/slop-run and build/slop-ubsan), not on
# the GCC build or the -O1 slopcc build (build/slop-O1-*).
SMALL_STACK_TESTS = frozenset({
    "test_deep_recursion_through_nested_bodies",
    "test_eval_and_dot_nesting_with_a_small_stack",
    "test_nesting_limits_with_a_small_stack",
})


def left_out_tests(names, env, build, suffix):
    """Validate SLOPSH_LEFT_OUT and return the test names it leaves out (#393)."""
    left_out = env.get("SLOPSH_LEFT_OUT", "").split()
    if not left_out:
        return []
    unknown = [name for name in left_out if name not in names]
    if unknown:
        raise SystemExit(f"slopsh-test{suffix}: FAIL: SLOPSH_LEFT_OUT names no test: "
                         f"{' '.join(unknown)}")
    if sys.argv[1:] != ["--unoptimised-slopcc"]:
        raise SystemExit(f"slopsh-test{suffix}: FAIL: SLOPSH_LEFT_OUT is only for the "
                         f"unoptimised slopcc build; refused for {build}")
    if all(name in left_out for name in names):
        raise SystemExit(f"slopsh-test{suffix}: FAIL: SLOPSH_LEFT_OUT leaves no tests to run")
    outside = [name for name in left_out if name not in SMALL_STACK_TESTS]
    if outside:
        raise SystemExit(f"slopsh-test{suffix}: FAIL: SLOPSH_LEFT_OUT leaves out tests "
                         f"outside D-149's small-stack tests: {' '.join(outside)}")
    return left_out


if __name__ == "__main__":
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    report = reports / f"slopsh{SUFFIX}-{stamp}-{os.getpid()}.txt"
    names = unittest.defaultTestLoader.getTestCaseNames(SlopshTests)
    left_out = left_out_tests(names, os.environ, BUILD, SUFFIX)
    remaining = [name for name in names if name not in left_out]
    with report.open("w") as stream:
        result = unittest.TextTestRunner(stream=stream, verbosity=2).run(
            unittest.TestSuite(SlopshTests(name) for name in remaining)
        )
    print(f"slopsh-test{SUFFIX}: {'PASS' if result.wasSuccessful() else 'FAIL'} "
          f"({result.testsRun} tests); report: {report}")
    for name in left_out:
        print(f"slopsh-test{SUFFIX}: LEFT OUT: {name}: "
              f"{os.environ.get('SLOPSH_LEFT_OUT_REASON', 'no reason given')}")
    # Checks that cannot hold for this user (e.g. mode-0 files as root) are named.
    for test, reason in result.skipped:
        print(f"slopsh-test{SUFFIX}: SKIP: {test}: {reason}")
    if not result.wasSuccessful():
        print(report.read_text(), end="")
        raise SystemExit(1)
