"""Phase 1 language, process, and terminal checks with the real Slopbox."""

import errno
import os
from pathlib import Path
import random
import select
import signal
import subprocess
import sys
import tempfile
import time
import unittest


ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
SHELL = BUILD / "bin" / "slopsh"
BOX = BUILD / "bin" / "slopbox"


class PhaseOne(unittest.TestCase):
    def setUp(self):
        work = BUILD / "test"
        work.mkdir(parents=True, exist_ok=True)
        directory = tempfile.TemporaryDirectory(prefix="slopsh-", dir=work)
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)
        for name in ("slopbox", "printf", "env", "cat"):
            (self.work / name).symlink_to(BOX)
        self.env = {"PATH": str(self.work), "INHERITED": "parent"}

    def run_shell(self, *args, data=b"", env=None):
        return subprocess.run([SHELL, *args], input=data, capture_output=True,
                              env=self.env if env is None else env, cwd=self.work,
                              timeout=5)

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
        self.assertIn(b":2:1: unsupported Slopsh language version", result.stderr)
        self.command("# slopsh-version: 1x\nprintf unexpected", status=2, output=b"",
                     diagnostic=b"unsupported Slopsh language version")
        for marker in ("#slopsh-version: 2", "# slopsh-version 2", "# Slopsh-version: 2"):
            with self.subTest(marker=marker):
                self.command(f"{marker}\nprintf unexpected", status=2, output=b"",
                             diagnostic=b"unsupported Slopsh language version")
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
        for suffix in ("'unclosed", '"unclosed', "escape\\", "| cat", "&& :",
                       "> result", "$(printf x)", "`printf x`", "${bad:-test}",
                       "ok; if", "ok; A=x printf y", "ok;; :"):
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
        scripts = [
            "name='two words'; printf '[%s]\\n' \"${name}\"",
            "export INHERITED=\"new value\"; slopbox env; unset INHERITED",
            "printf '%s\\n' \"${1}\" \"$#\"; exit 41",
            "printf '<%s>\\n' 'literal #;' a\\ b \"\\$1\"; :",
        ]
        for text in scripts:
            with self.subTest(text=text):
                args = ["-c", text, "script", "one arg"]
                actual = self.run_shell(*args)
                expected = subprocess.run(["/bin/sh", *args], capture_output=True,
                                          env=self.env, cwd=self.work, timeout=5)
                self.assertEqual(actual.returncode, expected.returncode)
                # The host shell may add PWD, SHLVL or other implementation variables.
                if "slopbox env" in text:
                    line = b"INHERITED=new value\n"
                    self.assertIn(line, expected.stdout)
                    self.assertIn(line, actual.stdout)
                else:
                    self.assertEqual(actual.stdout, expected.stdout)
                self.assertEqual(actual.stderr, expected.stderr)

    def test_generated_lexer_inputs(self):
        generator = random.Random(1)
        # Always one no-op command if it parses. No command separators or newlines.
        alphabet = "aB09_ \t$?{}#'\"`\\<>|()&"
        for _ in range(120):
            sample = "".join(generator.choices(alphabet, k=generator.randrange(1, 200)))
            result = self.run_shell("-c", ": " + sample)
            self.assertIn(result.returncode, (0, 2), (sample, result))
            self.assertEqual(result.stdout, b"")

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

                    self.assertEqual(read_prompt(), b"slopsh$ ")
                    os.write(master, b"printf 'unclosed\n")
                    self.assertIn(b"unclosed quote", read_prompt())
                    os.write(master, b"exit bad\n")
                    self.assertIn(b"usage: exit", read_prompt())
                    os.write(master, b"printf '%s' recovered; exit 23\n")
                    self.assertEqual(child.communicate(timeout=5)[0], b"recovered")
                    self.assertEqual(child.returncode, 23)
                finally:
                    if child.poll() is None:
                        child.kill()
        finally:
            os.close(slave)
            os.close(master)


if __name__ == "__main__":
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    report = reports / f"slopsh-{stamp}-{os.getpid()}.txt"
    with report.open("w") as stream:
        result = unittest.TextTestRunner(stream=stream, verbosity=2).run(
            unittest.defaultTestLoader.loadTestsFromTestCase(PhaseOne)
        )
    print(f"slopsh-test: {'PASS' if result.wasSuccessful() else 'FAIL'} "
          f"({result.testsRun} tests); report: {report}")
    if not result.wasSuccessful():
        print(report.read_text(), end="")
        raise SystemExit(1)
