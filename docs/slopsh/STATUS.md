# slopsh status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopsh

- **State:** SYSTEM-TESTED (implemented subset)
- **Implemented:** shared script/prompt parser, quoting and parameters, local/exported variables, command lists, PATH lookup, foreground execution, kernel shebang, language version marker, concurrent text pipes, ordered file and fd redirections, `&&`/`||`, `$(...)` command substitution, pathname expansion (`*` `?` `[...]`, classes), commands spanning lines with a `> ` continuation prompt (Stage 5 #4, D-027), `if`/`while`/`until`/`for`/`case`, `!`, subshells, `{ ...; }`, functions with `return` and `local`, `break`/`continue`, `cd`, here-documents (Stage 5 #5, D-028), `true`, `false`, `test` and `[` (Stage 5 #12, D-029), background lists and `$!`, `wait`, `trap` (EXIT and signals), job control with `jobs`, `fg`, `bg`, Ctrl-C and Ctrl-Z (Stage 5 #6, D-030), `"$@"`/`$*` (Stage 5 #7, D-031); prefix assignments (`x=1 cmd`), `readonly`, `exec` and `command` with `-p`/`-v`/`-V` (Stage 5 #13 PR 1, D-034), `set --` and the variable listing, `shift`, `eval`, `.` and `times` (PR 2, D-035), the `set` options `-abCefhmnuvx`, `-o` names with `ignoreeof`, `nolog`, `pipefail`, `set -o`/`+o` listings, `$-`, `>|` and the same options at invocation (PR 3, D-036), the `${...}` operators `:-` `-` `:=` `=` `:?` `?` `:+` `+` `%` `%%` `#` `##` and `${#x}`, tilde expansion with `~NAME` from `/etc/passwd` (PR 4, D-037), arithmetic `$((...))` on signed 64-bit integers with overflow errors (PR 5, D-038), `read` (`-r`, `-d`), `umask` (octal, symbolic, `-S`), `getopts` and `OPTIND` (PR 6, D-039), and `logout [STATUS]` as an extension synonym for `exit` (Stage 6 #5b, D-048); the interactive prompt from `~/.slopsh.conf` (D-101): left and right templates, `{user}` `{cwd}` `{mark}` `{status}` `{duration}`, status/duration hiding and colours; POSIX table and deviations in docs/slopsh/README.md
- **Missing:** rest of Phase 2 and Phase 5 (Stage 5), Phases 3, 4 and 6 (Stage 11); see [docs/slopsh/README.md](../slopsh/README.md) and [ROADMAP.md](../ROADMAP.md#stage-5--slopsh)
- **Builds:** ok 2026-12-23 (ELF audit, reproducibility); the sources include only slopsh's own and sloplibc's public headers
- **Tests:** 187 host tests (with the regression tests for the findings of three rounds of 2026-12-04 reviews of #31–#36; third round: `command exec` keeping prefix assignments temporary, a backslash-newline inside a tilde-prefix, Ctrl-C in `read` after a backslash on a byte-at-a-time terminal; second round: comment-only `.` files, a loop condition's status when it unwinds (also `while return 3`), `set -x` lines written with one write (a stress test of 200 traced pipeline stages), tilde expansion across a backslash-newline, `$(($x))` with the lowest 64-bit value, `read` escapes of newline and NUL; first round: `exec` redirections all or nothing, `$?` at the start of a `.` file, `set -e` on a compound command's own redirection, a 100-level budget for nested `${...}`/`$((...))` that ended a stack overflow, tilde only after the first `=`, the lowest 64-bit value in arithmetic variables, `read`'s terminator, `getopts` resets) including `read` (splitting, escapes, continuation, end of file, byte-by-byte input, Ctrl-C at the prompt), `umask` (octal, symbolic, `-S`, a new file's mode), `getopts` (grouped options, arguments, silent mode, `OPTIND` reset) with their errors, the prompt-configuration PTY cases (the shipped root example, left/right status and duration, hiding zero, the 1 s threshold, `NO_COLOR`, invalid settings, a narrow terminal, a long UTF-8 directory and quoted `#`), and the criterion-10 script `posix.sl`, which the QEMU self-test also runs through its `#!` line in all five slopinit images; arithmetic (every operator and base, variables, assignment operators, short-circuiting, nested expansions, 26 error cases including overflow, division by zero, shifts and nesting, `set -u`, in loops, here-documents, `case` and operator words; also run once on a UBSan-trap build of slopsh with no trap); also every `${...}` operator with and without `:` (only the needed word expanded, words with blanks, quotes, newlines and `}`), assignments and errors through them (readonly, positional, interactive recovery), lengths and pattern removal (bytes, quoted and expanded pattern parts), `set -u` with operators, operator syntax errors, operators in here-documents and `case`, tilde expansion (assignments, quoting, `HOME` unset, `~NAME`); also every `set` option (the `-e` exemptions, `-u` errors in each kind of word, `-x` trace format and `PS4`, `-C` with `>|` and devices, `-a`, `pipefail`, `-v` and `-n` scripts), the option listings read back, `$-`, invocation options and their errors, a shebang option, and on a pseudo-terminal `set +m`/`-m`, `set -b`, `ignoreeof`, `-n`, `-u` and `-e`; also `set` operands and the listing read back, `shift`, `eval` (joining, `break` and `exit` through it, syntax errors ending a script), `.` (PATH search, `return`, nesting, syntax errors with file positions, unreadable and missing files), `times` format, `eval`/`.` nesting under a 1 MiB stack and interactive recovery from their syntax errors, prefix assignments for programs, functions, regular and special builtins and with no command name, readonly variables (listing read back, every refusal, assignment errors ending a script, interactive recovery), `exec` with and without a command (126/127, kept descriptors, failed exec restoring descriptors and the signal mask on a pseudo-terminal), `command` and its `-v`/`-V`/`-p` errors, and malformed pipe/redirection input, injected close/restore, history-lock and window-size failures, and success and error paths for globbing, substitution, `&&`/`||`, multiline input, every compound command, functions, `local`, `cd`, here-documents and every `test`/`[` operator and usage error, background lists, `wait`, `jobs`, traps (EXIT, ignore, reset, listing, errors, `trap '' CHLD`, a CHLD action with a command, a job ending during a CHLD action), the 1,024-job limit and, on a pseudo-terminal, Ctrl-C, Ctrl-Z, `fg`, `bg`, job specs and terminal modes, plus nesting limits and deep recursion through nested bodies under a 1 MiB stack; all five slopinit QEMU suites run slopsh and slopbox together, including a two-line glob/substitution/`&&` command and a multi-line function with `local`, `cd`, `for`, `case`, a subshell and a here-document, and `test` device, directory and root permission checks; `run-test-slopsh` types into an interactive prompt on the QEMU console, including a two-line command, Ctrl-C at the prompt and on `cat`, an INT trap, `cat &`, `jobs`, `fg` and Ctrl-Z
- **Known problems:** 256 words and redirections per simple command; user fds 0–9; no backquotes (full list in docs/slopsh/README.md, "Deviations from POSIX"); `set -o vi` waits for the line editor, `-h` and `nolog` have no effect, `PS4` is not expanded, and `set -u` errors in a program's own redirections fail only that command (D-036); `export` of an unset readonly name is an error (D-034); `.` takes one operand (D-035); physical `cd` only; no `kill` builtin or job listing in subshells (D-030); no field splitting (by design, D-027) or structured pipes; `test` takes at most four arguments (no `-a`/`-o`) and checks `-r`/`-w`/`-x` with the real IDs (D-029)

### slopsh editor (Stage 5 #8/#9, prompt D-101)

- **State:** SYSTEM-TESTED
- **Implemented:** inline and multiline editing, searchable session history and private bounded snapshots, `PATH` and file completion, `TERM=dumb` fallback (D-040); Tab on an argument of `spam`, when it is the first command on the line, asks `spam completion` (own session without a terminal, 1 s, 64 KiB, hostile output filtered; D-137); lexical highlighting, explicit history-suggestion acceptance and `$HOME/.slopsh.conf` (D-042); UTF-8 letters shown and edited whole, NUL keystrokes ignored, only the visible suggestion accepted, unusable config reported (D-044); the same config now sets the left/right prompt, status and duration rules and colours (D-101), with SGR sequences and UTF-8 names measured in cells
- **Builds:** ok 2026-12-23 (`make slopsh-test` 187 tests and its UBSan build; ELF audit; `build/bin/slopsh` byte-identical across two clean builds)
- **Tests:** PTY editor cases in both host suites; new cases cover the shipped root example, left/right status and duration, `nonzero`/`always`/`never`, the 1 s threshold, `NO_COLOR`, invalid and untrusted config, a narrow terminal, a long UTF-8 directory and a quoted `#`; serial history recall, multiline and job-control checks in QEMU (`run-test-slopsh` PASS 52 checks)
- **Known problems:** only narrow Latin/Greek/Cyrillic/currency UTF-8 is shown as text (others `\xNN`); prompt values are limited to the real width and 200/120 cells and 2,048/1,024 bytes; the right prompt is hidden on a narrow terminal; no `PS1`/`PS2` or startup scripts (D-101); literal-word completion and lexical colouring; see [editing reference](../slopsh/README.md#interactive-editing-and-history)

### slopsh UBSan and lexer/parser suite (Stage 5 #10)

- **State:** UNIT-TESTED
- **Implemented:** `slopsh-ubsan`, `slopsh-test-ubsan`, `slopsh-fuzz` (D-041)
- **Builds:** ok 2026-12-23 (ELF audits)
- **Tests:** 187 host tests including instrumented fault injection; 12,288 generated syntax-only inputs (12,122 distinct, seed `0x5a10`) in 5.08 s, plus line/word limits and NUL checks; scratch checks confirmed the runner rejects SIGILL, SIGSEGV and expiry of the per-input timeout

## Known issues

- slopsh `$(...)` costs one fork per substitution and its output is never split into
  fields, so `for f in $(ls)`-style scripts need rewriting (D-027); glob results are
  sorted by insertion sort, bounded by the 4,096-argument limit. Backquotes and
  `$((...))` are syntax errors.
- slopsh here-documents use `memfd_create(2)`; a project-built kernel must keep
  `CONFIG_MEMFD_CREATE` (D-028). `cd` is physical only (no `-L`, no `CDPATH`), and
  case patterns treat expansion results literally, and a here-document inside
  `$(...)` must have its body before the `)`; all go into the POSIX deviation
  table (Stage 5 #7).
- slopsh job control (D-030) has no `kill` builtin (`kill %1`), lists no jobs in
  subshells, sends no SIGHUP to jobs when it exits, and `wait` does not return for a
  stopped job. A Ctrl-C typed in the instant between starting a command and handing it
  the terminal reaches the shell instead (it abandons the rest of the line once the
  command ends). Two host tests rely on short sleeps (0.2–0.3 s) to let a command take
  the terminal or `wait` block; the suite passed in all 9 runs after they were added (2026-12-04).
- slopsh's prompt is configured only in `~/.slopsh.conf` and only when the editor
  starts (D-101); `PS1`/`PS2`, executable startup files and dynamic prompt commands
  are not supported. The left prompt is limited to 200 cells, the right prompt to 120,
  and the right prompt is hidden on a terminal too narrow for both. A blank line keeps
  the previous status and duration; only a command that runs replaces them.

- `slopsh-test` can wait forever instead of failing: several tests open a FIFO for writing
  without a time limit, and that open waits until a background `cat` of slopsh reads it. If the
  job never starts, for example in `test_interactive_options`, the suite hangs.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-249,
   slopsh-001). The files are ready; the first release there is 0.1.0.
2. Stage 7 (bugs and known issues, D-032).
