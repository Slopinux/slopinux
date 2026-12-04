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


    # Stage 5 #5: compound commands, functions, cd and here-documents.
    # Slopbox has no true/false; these functions stand in for them.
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
        if os.getuid() != 0:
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
