"""Shell language, process, and terminal checks with the real Slopbox."""

import errno
import os
from pathlib import Path
import random
import resource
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
FAULT_SHELL = BUILD / "bin" / "slopsh-fault-test"
SH_ARGUMENT_BYTES = 131072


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
        for suffix in ("'unclosed", '"unclosed', "escape\\", "|", "|> cat", "& :",
                       "> result |", "$((1 + 1))", "`printf x`", "${bad:-test}",
                       "&&", "||", "$(printf x", "$(printf ')'", ") :", "x &",
                       "ok; if", "ok; A=x printf y", "ok;; :", "ok >",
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
        scripts = [
            "name='two words'; printf '[%s]\\n' \"${name}\"",
            "export INHERITED=\"new value\"; slopbox env; unset INHERITED",
            "printf '%s\\n' \"${1}\" \"$#\"; exit 41",
            "printf '<%s>\\n' 'literal #;' a\\ b \"\\$1\"; :",
            "printf '%s' 'two words' | cat | wc -c",
            "printf '%s' first >file; printf '%s' second >>file; cat <file",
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

                    self.assertEqual(read_prompt(), b"slopsh$ ")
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
        if os.geteuid() != 0:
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
                     "printf unexpected; $((1))", "printf unexpected; `printf x`",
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
                     "printf a &", "printf a & printf b", "printf a &&", "printf a ||\n"):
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


if __name__ == "__main__":
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    report = reports / f"slopsh-{stamp}-{os.getpid()}.txt"
    with report.open("w") as stream:
        result = unittest.TextTestRunner(stream=stream, verbosity=2).run(
            unittest.defaultTestLoader.loadTestsFromTestCase(SlopshTests)
        )
    print(f"slopsh-test: {'PASS' if result.wasSuccessful() else 'FAIL'} "
          f"({result.testsRun} tests); report: {report}")
    if not result.wasSuccessful():
        print(report.read_text(), end="")
        raise SystemExit(1)
