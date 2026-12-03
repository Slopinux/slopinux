# Slopsh language version 1

Slopsh is the native shell for Slopinux. `make slopsh` builds and audits
`build/bin/slopsh`. The slopinit images install it as `/bin/slopsh` and set
`SHELL` to that path. `make run` still runs the system self-tests; `make run-slopsh`
boots an image whose `shell` unit puts a Slopsh prompt on the console (D-025). There,
Ctrl-C ends the shell together with the running command (Slopsh has no signal
handling yet) and slopinit starts a fresh prompt a second later; `slopctl poweroff`
ends the VM.

Stage 5 covers Phases 1, 2 and 5 (Unix shell and interactive editing); Phases 3, 4
and 6 (typed scripting, structured pipelines, Slopbox structured output) are Stage 10
([ROADMAP](ROADMAP.md#stage-5--slopsh), D-026).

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

- A physical line contains commands or pipelines separated by `;`, optionally with one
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
  splitting, pathname expansion, or re-parsing of expanded text in the current subset.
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
colon are optional. Omitting it selects version 1. An unsupported version in
that location is rejected before any script command runs. Slopsh is implementing
version 1 incrementally; new constructs require implementation and tests before
they become part of this reference. A future breaking language change requires a
new version rather than changing the interpretation of marked scripts.

Slopsh limits each physical line to 16,384 bytes and 256 words and redirections, and each
expanded command to 131,072 bytes including argument terminators. The kernel
also enforces executable argument and environment limits. Line/column errors
use byte offsets; UTF-8 bytes in arguments are preserved. NUL is rejected in
script input. Quotes and escapes cannot span physical lines yet. Operators such
as `&&` and `$()` or unquoted reserved words such as `if` at the start of a
command produce syntax errors. Globs and tildes are passed literally. `cd`,
functions, control flow, here-documents, shell-level signal handling and job control
are still pending.

## Text pipelines and redirections

```sh
printf '%s\n' 'ready' 'waiting' | grep -F ready >output.txt
printf '%s\n' 'done' >>output.txt
cat <output.txt
slopbox ls /missing >combined.log 2>&1
```

- `|` connects stdout of each stage to stdin of the next. Stages run concurrently
  and Slopsh waits for every stage. The last stage determines the pipeline's exit
  status. A builtin or assignment in a pipeline affects only that stage; for
  example, `: | exit 7` produces status 7 without exiting the shell.
  `pipefail`, `||`, `|&` and structured `|>` are not implemented.
- Use `[n]<word` to open a file for input, `[n]>word` to truncate or create an
  output file, and `[n]>>word` to append. `n` defaults to 0 for input and 1 for
  output. A literal decimal `n` must touch its operator to designate a descriptor;
  for example `2>file` redirects stderr, while `2 >file` supplies an argument `2`
  and redirects stdout. Use `n<&m` and `n>&m` to duplicate a descriptor open in
  the requested direction, or `n<&-` and `n>&-` to close it. User redirections
  support descriptors 0 through 9. New files use mode `0666` restricted by umask.
- Redirections apply left to right after pipe connections. Thus `>file 2>&1`
  sends both output streams to the file, while `2>&1 >file` duplicates the
  original stdout into stderr first. A failed redirection prevents its command
  from running; earlier effects such as creating an empty file still count.
  If redirection setup fails on a stand-alone `exit`, `export`, `unset` or `:`,
  a non-interactive script stops with status 1 and an interactive shell continues.
  A stand-alone builtin temporarily uses the redirected descriptors and restores
  the shell's descriptors afterward. If a standard descriptor cannot be restored,
  Slopsh reports the failure and exits. A failure to close a backup is reported
  and sets status 1 while leaving the shell running. A redirection can also stand alone.

## Architecture and Slopbox interface

The lexer validates words with the same quote scanner used at expansion time.
The parser produces an AST of pipeline, command, argument and redirection spans.
The evaluator expands those spans after parsing and passes argv to the process
layer. The process layer handles PATH search, `execve` and child waiting. The
pipeline layer uses `fork` and `pipe2` to set up concurrently running stages.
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

## Implementation reports

### Phase 1: minimal shell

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

### Phase 2 increment: text pipes and redirections

The host tests exercise a pipeline larger than a pipe buffer, last-stage exit
status, builtin isolation, redirect order and overrides, closed standard
descriptors, and a descriptor limit that forces pipeline setup to fail before a
stage can open a file. The QEMU smoke test composes Slopbox `printf`, `grep` and
`cat`. `make slopsh-bench` adds a 4.25 MB `cat | wc` workload. See
[D-024](DECISIONS.md#d-024--text-pipelines-start-concurrently-with-ordered-redirections)
for the process and descriptor decisions.

The 2026-12-03 benchmark measured 51,952 bytes of ELF, 0.181 ms median startup,
0.389 ms for one Slopbox command, 1.122 ms for the 1,000-line script, 12.234 ms
for the text pipeline, and 96 KiB RSS for the waiting shell. After review, 31 shell
host tests, `make check` and all eight QEMU suites passed.
