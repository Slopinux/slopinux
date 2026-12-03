# Slopsh language version 1 — Phase 1

Slopsh is the native shell for Slopinux. `make slopsh` builds and audits
`build/bin/slopsh`. The slopinit test image installs it as `/bin/slopsh` and sets
`SHELL` to that path. The default boot still runs the system self-tests.

```sh
build/bin/slopsh -c 'name="Slopinux"; /bin/printf "Hello, %s\n" "$name"'
build/bin/slopsh my-script.sl 'one argument'
build/bin/slopsh
```

With no arguments, Slopsh reads stdin. It shows `slopsh$ ` on stderr if both
stdin and stderr are terminals. Terminal line editing in this phase is provided
by the kernel's canonical mode. There are no startup files. Use `--` before a
script name beginning with `-`. With a script file, `$0` is that file name and
the remaining arguments start at `$1`. For `-c COMMAND [NAME [ARG ...]]`,
`NAME` replaces `$0` and `ARG` starts at `$1`.

## Syntax and execution

```sh
#!/bin/slopsh
# slopsh-version: 1
project=Slopinux title="Welcome to $project"
export EDITOR=vim
printf '%s: %s\n' "$title" "$1"
exit "$?"
```

- A physical line contains simple commands separated by `;`, optionally with one
  trailing semicolon. Spaces and tabs separate words. A `#` beginning a word
  starts a comment; `a#b` is literal. Blank lines and comments preserve the
  previous status. Slopsh parses the full line before executing its commands.
- Single quotes preserve every enclosed byte. Double quotes allow parameter
  expansion and backslash escapes of `$`, backtick, `"`, and `\`. Backslash
  outside quotes protects the next byte. Adjacent quoted and bare segments
  concatenate, and `""` and `''` supply empty arguments.
- `$NAME` and `${NAME}` expand variables. `$?` is the previous status, `$#` is the
  argument count, `$$` is the shell's PID, and `$0`–`$9` and `${N}` access
  positional arguments. Use `${10}` for position ten; `$10` is `$1` followed by
  `0`. Unset parameters expand to empty strings. A lexical word always produces
  one argument, even after an empty unquoted expansion. There is no field
  splitting, pathname expansion, or re-parsing of expanded text in Phase 1.
- An assignment-only command, `NAME=VALUE [NAME=VALUE ...]`, updates variables
  from left to right. Names match `[a-zA-Z_][a-zA-Z_0-9]*`. New names stay local
  to the shell unless exported. Inherited environment names retain their export
  status when assigned. `export NAME[=VALUE] ...` exports the current value
  (empty for a new name) or sets a new value; `unset NAME ...` removes either
  kind of variable. These builtins take operands and do not list variables.
  Prefix assignments on external commands are unsupported.
- `:` succeeds without doing work. `exit [STATUS]` ends the shell with the last
  status, or a decimal status from 0 to 255. An invalid operand reports usage
  and terminates a script with status 2. At the prompt it returns status 2
  and leaves the shell running.
- A command containing `/` is passed directly to `execve`. Other names search
  `PATH` left to right, using `/bin:/usr/bin` if unset. An empty `PATH` component
  means the current directory. Slopsh passes separate argv entries and exported
  variables to the child, inherits stdin/stdout/stderr, and waits in the foreground.
  An executable text file must have a valid interpreter shebang; Slopsh does not
  fall back to another interpreter on `ENOEXEC`.
- A child exit code is a normal result. Slopsh reports `128 + signal` for a child
  terminated by a signal, 127 for a command it could not find, and 126 for a
  command it could not execute. Failure to expand words or use a system API
  returns 1; syntax and usage errors return 2. A nonzero command result does not
  terminate a script. A syntax error stops a script and discards the offending
  line; interactively it returns to the prompt. EOF returns the last status (0
  when no command ran).

An optional `# slopsh-version: 1` header goes on the first line or immediately
after a shebang. The marker is case-insensitive, and space after `#` and the
colon are optional. Omitting the marker selects version 1. An unsupported version
in that location is rejected before any script command runs. Phase 1 implements a subset
of version 1; new constructs require working implementations and tests before
they become part of this reference. A future breaking language change requires
a new version rather than changing the interpretation of marked scripts.

Phase 1 limits each physical line to 16,384 bytes and 256 words, and each
expanded command to 131,072 bytes including argument terminators. The kernel
also enforces executable argument and environment limits. Line/column errors
use byte offsets; UTF-8 bytes in arguments are preserved. NUL is rejected in
script input. Quotes and escapes cannot span physical lines yet. Operators
such as `|`, `>`, `&&` and `$()` or unquoted reserved words such as `if` at the
start of a command produce syntax errors. Globs and tildes are passed literally.
`cd`, functions, control flow, redirections, pipelines, shell-level signal
handling and job control are not implemented in this phase.

## Architecture and Slopbox interface

The lexer validates words with the same quote scanner used at expansion time.
The parser produces a command-list AST containing source spans. The evaluator
expands those spans after parsing and passes the resulting argv to the process
layer. The process layer handles `fork`, PATH search, `execve` and `waitpid`.
Variable storage and terminal detection are separate. The same parser and
evaluator serve `-c`, script files, and the prompt. New syntax extends that AST,
and future `run()` calls should supply argv directly to the process layer.

Slopsh uses Slopbox through `slopbox COMMAND ...` or the normal command symlinks,
preserving arguments, streams and status. Slopbox `ps` renders a table with
PID, PPID, state and the kernel's short command name. Its display widths and
command text make whitespace splitting unsuitable for automation. A first
candidate for Phase 6 is `slopbox ps --json`: serialize the same process
records, keep PID/PPID numeric, define how command bytes become JSON strings,
leave diagnostics on stderr, and retain the current table and status behavior
by default. Use explicit JSON conversion in Slopsh; there is no shared ABI or
Slopsh-specific protocol in Phase 1. See [D-023](DECISIONS.md#d-023--slopsh-phase-1-uses-freestanding-c-and-the-unix-process-interface)
for the language choice.

## Phase report

`make slopsh-test` covers words, parser errors, expansion, environment
isolation, exit and signal status, inherited streams, script entry points, a
representative POSIX subset, bounded generated inputs, and a PTY prompt. The
slopinit QEMU suite checks the installed shell against Slopbox and executes a
real `#!/bin/slopsh` script. `make slopsh-bench` reports binary size, startup,
one external command, a 1,000-line script and working-set RSS on the host. Text
and structured pipeline benchmarks follow the corresponding implementations.

On the development host on 2026-12-03, the audited ELF was 47,248 bytes.
Warm medians (60 samples, including host process launch) were 0.170 ms for
`-c ':'`, 0.370 ms for one Slopbox command, and 0.936 ms for the 1,000-line
script. The waiting shell used 76 KiB RSS after one assignment and external
command. After review, `make check` and all eight `make run-tests` QEMU suites
passed, including a direct `nolog` image build and Slopsh smoke checks inside it.
