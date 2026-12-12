# Slopsh language version 1

Slopsh is the native shell for Slopinux. `make slopsh` builds and audits
`build/bin/slopsh`. The slopinit images install it as `/bin/slopsh` and set
`SHELL` to that path. `make run` (also `make run-slopsh`) boots an image whose
`shell` unit puts a Slopsh prompt on the console (D-025, D-043), with
job control: Ctrl-C ends the running command, Ctrl-Z stops it, and the shell keeps
running (D-030); `slopctl poweroff` ends the VM. The system self-test images run
through `make run-tests`.

Stage 5 covers Phases 1, 2 and 5 (Unix shell and interactive editing); Phases 3, 4
and 6 (typed scripting, structured pipelines, Slopbox structured output) are Stage 11
([ROADMAP](../ROADMAP.md#stage-5--slopsh), D-026).

```sh
build/bin/slopsh -c 'name="Slopinux"; /bin/printf "Hello, %s\n" "$name"'
build/bin/slopsh my-script.sl 'one argument'
build/bin/slopsh
```

With no arguments, Slopsh reads stdin. It shows the configured prompt (the
default is `slopsh$ `) on stderr if both stdin and stderr are terminals. The
interactive editor and the prompt configuration are described below. Slopsh does
not execute startup scripts; `~/.slopsh.conf` is data. Use `--` before a
script name beginning with `-`. With a script file, `$0` is that file name and
the remaining arguments start at `$1`. For `-c COMMAND [NAME [ARG ...]]`,
`NAME` replaces `$0` and `ARG` starts at `$1`.

## Interactive editing and history

The editor runs on a foreground controlling terminal when `TERM` is set and is
other than `dumb`. With `TERM=dumb` or `TERM` unset, Slopsh uses the existing
terminal line discipline and emits no editor escapes. Scripts and pipe input do
not use the editor, load history or read its configuration.

| Key | Action |
|---|---|
| Left / Right, Ctrl-B / Ctrl-F | Move one character; at a line boundary, cross to the adjacent line. Right or Ctrl-F at the end of the draft accepts the visible part of a suggestion. |
| Home / End, Ctrl-A / Ctrl-E | Move to the start / end of the current physical line. |
| Backspace / Delete, Ctrl-D | Delete the character before / at the cursor. Ctrl-D on an empty prompt signals EOF. |
| Ctrl-U / Ctrl-K | Delete to the start / end of the current physical line. |
| Up / Down | Move between physical lines; at the top / bottom, recall older / newer history. |
| Ctrl-P / Ctrl-N | Recall older / newer history directly. Down past the newest entry restores the draft and cursor. |
| Ctrl-R | Search history backwards by substring as you type. Repeat Ctrl-R for an older match; Enter copies the match into the editor; Ctrl-G or Escape cancels the search. |
| Tab | Complete at the end of a word. Ctrl-V then Tab inserts a literal tab. |
| Enter | Submit the whole buffer. If the parser needs more input, it appends a newline and opens the `> ` prompt. |
| Ctrl-C | Discard the whole draft and return to the prompt with status 130. |

Use Up or Left at `> ` to revise an earlier line before the command runs. The
editor displays the current physical line in a horizontally scrolling row; an
earlier line is labelled with its number. The editor displays selected UTF-8
characters as one cell (Latin including Polish, IPA, Greek, Cyrillic and currency
signs), and movement and deletion step over them whole (D-044).
Every other byte that is not printable ASCII, including tabs, combining marks,
wide characters, zero-width and bidirectional controls, C1 controls and
malformed or overlong UTF-8 and soft hyphens, is shown as `\xNN` and edited one
byte at a time. If another key interrupts a partial sequence, its bytes are
shown before that key takes effect. A NUL keystroke (Ctrl-Space, Ctrl-@) rings
the bell and inserts nothing. Limits are 16 KiB per physical line and 64 KiB
per command. An oversized submission is discarded. `set -v` prints the edited
command when it is submitted in full.

Tab searches executable regular files on `PATH` in simple command positions
(including after `|`), and files or directories for arguments, redirections
and explicit paths. A unique match can add a space or a directory slash;
multiple matches extend only to their common prefix. If there is no extension,
the editor rings the bell. Literal and backslash-escaped prefixes are supported;
there is no completion inside quotes, expansions or here-documents. Hidden
names are offered only after a leading dot. Inserted shell metacharacters are
escaped so a completion stays one word.

For an argument of `spam`, Tab first asks the program (D-137). This happens when
all of these hold:
- the command word is literally `spam`;
- it is the first command on the line: no `;`, `&`, `|`, `&&`, `||`, `)` or
  newline comes before it;
- no shell function named `spam` exists;
- every word before the cursor is a plain literal word: no quotes, expansions,
  patterns, `~`, redirections or assignment prefix, and at most 64 words after
  `spam`, the word being completed included.

Slopsh then runs the `spam` that the shell's current `PATH` gives, as
`spam completion WORD... PREFIX`, and completes from the names it prints, one
per line. Tab does not evaluate the line, which is why an earlier command on it
turns the hook off.

The helper gets `/dev/null` as input and error output and leads its own session
without a controlling terminal, so it cannot write to the screen; if it cannot
start that session, it does not run. It is killed, with its own children, if it
runs longer than 1 second or writes more than 64 KiB. Names that are empty, longer
than 255 bytes, contain a space or a byte outside printable ASCII, or do not
start with the prefix are ignored. Output without a final newline, or a nonzero
exit status, discards the whole answer. Every failure is silent, a failed `fork`
included. When the helper offers nothing, file names are completed as usual. A
`CHLD` trap runs once for the helper, as for any other child of the shell.

On the editing row, quoted text is yellow, operators are cyan, and comments
are dim. This is lightweight lexical highlighting of the draft; for example,
it treats the contents of double quotes as quoted text and does not parse
nested substitutions or here-document bodies separately.

At the end of a new draft, Slopsh looks for the newest history entry with the
draft as an exact prefix. When that entry can extend the current line, the
matching suffix appears dimmed after the cursor, up to the available screen
space. Right or Ctrl-F inserts the part that is visible; on a narrow screen,
press it again for the next part. Enter submits only what is in the
buffer, so it never implicitly accepts a suggestion.

History keeps the latest 100 commands in memory. An entire multiline command
is one entry; empty submissions and consecutive duplicates are skipped.
`set -o nolog` disables recording while the option is on. At startup Slopsh
uses the absolute `HOME` path for `$HOME/.slopsh_history` if the directory is
owned by the current user and is not group- or world-writable. The file is a
NUL-delimited snapshot of at most 100 entries and 256 KiB. Slopsh reads only
private, singly linked regular files with mode `0600` and the current user's
ownership. A private `.slopsh_history.lock` serializes writes from different
sessions; each save merges with the latest snapshot and evicts the oldest
entries first. If persistence is unavailable, the session history still works.

### Editor and prompt configuration

The editor reads `$HOME/.slopsh.conf` once at startup. The file is data, not a
script: one `key = value` setting per line, with blank lines and `#` comments.
An unquoted value ends at `#` and is trimmed; a double-quoted `"..."` value
keeps its spaces and `#` and accepts only `\\` and `\"` escapes. If a key occurs
more than once, the last value wins. Slopsh accepts up to 4 KiB from a singly
linked regular file owned by the user with no group or world write permissions,
under the same trusted `HOME` used for history. A missing file is silently
skipped. An untrusted file (a symbolic link, another owner, group- or
world-writable, several links, not a regular file), one that cannot be opened
or read, a syntactically invalid file, an unknown prompt token, a control byte,
an embedded NUL or excess size produces a diagnostic and leaves every default
in effect.

The editor settings are:

```ini
highlight = on
suggestions = on
```

The prompt settings are:

```ini
# left prompt; tokens are described below
prompt = "{user}@{cwd} {mark} "
# optional right prompt, at the right edge
prompt_right = "{status} {duration}"
# show the exit status: nonzero | always | never
prompt_status = nonzero
# show the command duration: on | off
prompt_duration = on
# the minimum duration to show, in milliseconds (0 shows every command)
prompt_duration_min_ms = 1000
# colours: auto | on | off
prompt_colors = auto
```

The built-in defaults are `prompt = "slopsh$ "` and an empty `prompt_right`, so
a file is needed to change the prompt. [config/slop/slopsh-root.conf](../../config/slop/slopsh-root.conf)
is the same example written for `/root/.slopsh.conf`; it is not installed by an
image. Tokens:

| Token | Value |
|---|---|
| `{user}` | the current user name, or the numeric uid when the database has no entry |
| `{cwd}` | the current directory; a leading `$HOME` becomes `~`; a long path keeps its tail, prefixed with `...` |
| `{mark}` | `#` for root and `$` otherwise |
| `{status}` | the exit status of the last command that ran |
| `{duration}` | how long that command took: `123ms`, `1.2s` or `1m02s` |
| `{bold}` `{dim}` `{red}` `{green}` `{yellow}` `{blue}` `{magenta}` `{cyan}` `{reset}` | style; no screen cells |
| `{{` `}}` | literal `{` and `}` |

The left prompt is always shown. With `prompt_status = nonzero`, a status of
zero is hidden; `always` shows it in green, `never` hides it. `{duration}` is
shown only when it is at least `prompt_duration_min_ms`; the default hides
commands that finish inside a second. The right prompt is right-aligned when
the terminal has room for it; when it has no visible status or duration it is
hidden, and it is not shown at the `> ` continuation prompt. The editable row
reserves its width and one gap cell, so typing never overwrites it; a terminal
too narrow for both hides the right prompt.

`prompt_colors = auto` enables prompt colours unless `NO_COLOR` is set (any
value, including empty) or `TERM=dumb`; `on` forces them and `off` removes every
prompt SGR sequence. The editor's own highlighting is separate. `{user}`,
`{cwd}` and the style names above expand to SGR sequences only; control bytes in
a dynamic user name or directory are shown as `?` and never reach the terminal.

A prompt is at most 200 screen cells and the right prompt at most 120; the
longest configurable values are 2,048 and 1,024 bytes respectively. The left
prompt is further shortened to fit the terminal width, reserving 11 editing
cells and leaving the last column unused to avoid wrapping. Long directory
paths keep their tail within that budget; literal text is cut at a whole glyph.
The editor uses at most 240 columns. If even the minimum editing row cannot
fit (or the terminal shrinks between prompt building and editor entry), it
uses the plain line reader instead of issuing cursor moves outside the row. The prompt
is rebuilt once per command into fixed buffers, without starting a process or
allocating memory; the user name is resolved once at startup, the directory once
per prompt, and `clock_gettime` is called twice around an executed command. The
configuration is read only when the interactive editor starts: scripts, pipes
and `TERM=dumb` keep the simple `slopsh$ ` prompt and read no config. `PS1` and
`PS2` are not shell variables; this file is the only prompt configuration.

## Syntax and execution

```sh
#!/bin/slopsh
# slopsh-version: 1
project=Slopinux title="Welcome to $project"
export EDITOR=vim
printf '%s: %s\n' "$title" "$1"
exit "$?"
```

- A command is a list of pipelines separated by `;` or newlines and joined by
  `&&` and `||`, optionally with one trailing semicolon. Spaces and tabs separate
  words. A `#` beginning a word starts a comment that runs to the end of the
  physical line; `a#b` is literal. Blank lines and comments preserve the previous
  status. Slopsh reads physical lines until they form a complete command (see
  *Multiline input* below), parses all of it, and only then executes it.
- Single quotes preserve every enclosed byte. Double quotes allow parameter
  expansion and backslash escapes of `$`, backtick, `"`, and `\`. Backslash
  outside quotes protects the next byte. Adjacent quoted and bare segments
  concatenate, and `""` and `''` supply empty arguments.
- `$NAME` and `${NAME}` expand variables. `$?` is the previous status, `$#` is the
  argument count, `$$` is the shell's PID, and `$0`–`$9` and `${N}` access
  positional arguments. Use `${10}` for position ten; `$10` is `$1` followed by
  `0`. Unset parameters expand to empty strings. `$(...)` is command
  substitution (below). Apart from pathname expansion of unquoted pattern
  characters, a lexical word always produces one argument, even after an empty
  unquoted expansion. There is no field splitting and no re-parsing of expanded
  text: `$x` and `$(cmd)` are never split into several arguments or globbed.
  The one exception is **`$@`**: it gives each positional parameter as its own
  argument (`"a$@b"` with `1 2` gives `a1` and `2b`), and a word made only of
  `$@` gives no argument when there are none (`''"$@"` and `""$@` still give one
  empty argument). An empty parameter is an empty argument, also unquoted. **`"$*"`** joins them with spaces into one argument; unquoted
  `$*` behaves like `$@`. Where one string is needed (assignments, redirection
  targets, `case` words, here-documents) both join with spaces. A word that `$@`
  turns into several arguments is not globbed. `${@}`, `${*}`, `${#}`, `${?}`,
  `${$}` and `${!}` are the braced forms.
- An assignment-only command, `NAME=VALUE [NAME=VALUE ...]`, updates variables
  from left to right. Names match `[a-zA-Z_][a-zA-Z_0-9]*`. New names stay local
  to the shell unless exported. Inherited environment names retain their export
  status when assigned. `export NAME[=VALUE] ...` exports the current value
  (empty for a new name) or sets a new value; `unset NAME ...` removes either
  kind of variable. These builtins take operands and do not list variables.
  `NAME=VALUE` words before a command name are *prefix assignments*; see
  "Prefix assignments, `readonly`, `exec` and `command`" below.
- `:` succeeds without doing work. `exit [STATUS]` ends the shell with the last
  status, or a decimal status from 0 to 255. `logout [STATUS]` is an extension
  synonym for `exit` (used by a login session). An invalid operand reports usage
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
  command; interactively it returns to the prompt. EOF returns the last status (0
  when no command ran).

An optional `# slopsh-version: 1` header goes on the first line or immediately
after a shebang. The marker is case-insensitive, and space after `#` and the
colon are optional. Omitting it selects version 1. An unsupported version in
that location is rejected before any script command runs. Slopsh is implementing
version 1 incrementally; new constructs require implementation and tests before
they become part of this reference. A future breaking language change requires a
new version rather than changing the interpretation of marked scripts.

Slopsh limits each physical line to 16,384 bytes; each complete command (all
its physical lines, joined by newlines, including compound commands and
here-document bodies) to 65,536 bytes; each simple command to 256 words and
redirections, and each pipeline to 256 stages; compound commands to 100 levels
of nesting in the text, function calls to 256, and compound commands and calls
being executed together to 1,000 levels (reaching a depth limit reports
"nested too deeply" and abandons the whole top-level command with status 1;
the next one runs normally); and each expanded command to 4,096
arguments and 131,072 bytes including argument terminators. The kernel also
enforces executable argument and environment limits. Errors give the physical
line and byte column; UTF-8 bytes in arguments are preserved. NUL is rejected
in script input. Backquotes and the reserved words `in` (outside
`for`/`case`), `function`, `select`, `let`, `const`, `fn`, `try` and `catch` in
command position produce syntax errors.

## Compound commands, functions, `cd` and here-documents

```sh
backup() {
    local source="$1" target="$2"
    cd "$source" || return 1
    for file in *.conf; do
        case $file in
            local-*) continue ;;
            *) slopbox cp "$file" "$target/$file" || return ;;
        esac
    done
}
if ! backup /etc/slop /tmp/backup; then
    slopbox cat >&2 <<EOF
backup of $HOME failed
EOF
fi
```

- **Reserved words** (`if then elif else fi while until do done for in case
  esac { } !`) are recognised only unquoted, as a whole word, where a command
  starts (`in` after `for NAME`/`case WORD`). A closing word needs a separator
  before it: `{ cmd; }`, not `{ cmd }`. A compound command may be followed by
  redirections, which apply to the whole command, and then by `|`, `&&`, `||`,
  `;` or a newline. Compound commands may span any number of lines; at the
  prompt each further line gets the `> ` prompt.
- **`if list; then list; [elif list; then list;]... [else list;] fi`** runs the
  first branch whose condition list ends with status 0. Its status is that of
  the branch that ran, or 0 when none did.
- **`while list; do list; done`** and **`until`** repeat while the condition
  succeeds (fails, for `until`). **`for NAME in WORD...; do list; done`** sets
  `NAME` to each expanded word in turn (globs expand; `for NAME; do` and
  `for NAME do` iterate over `$1`, `$2`, ...). Loop statuses are those of the
  last body run, or 0 when the body never ran. `NAME` keeps its last value.
- **`break [N]`** leaves `N` (default 1) enclosing loops and **`continue [N]`**
  starts the next iteration of the `N`th; `N` above the nesting depth means the
  outermost loop. Outside a loop they report an error with status 1; `N` must be
  a positive decimal number (status 2 otherwise). Loops do not extend into
  function calls, subshells or pipeline stages.
- **`case WORD in [(]PATTERN[|PATTERN]...) list ;; ... esac`** runs the first
  item with a matching pattern; the last `;;` is optional and a body may be
  empty. Patterns use the pathname-expansion syntax (`*`, `?`, `[...]`) matched
  against the whole word, `/` and leading dots included. As with globbing, only
  pattern characters written unquoted in the script act: in `case $x in $p)`
  the value of `$p` is matched literally. Status: the item's, or 0 if none matched.
- **`! pipeline`** inverts the status: 0 becomes 1 and anything else becomes 0.
- **`( list )`** runs `list` in a forked copy of the shell. Variable changes,
  `cd`, `exit` and function definitions stay inside it. **`{ list; }`** groups
  commands in the shell itself.
- **`NAME() compound-command`** defines a function (the body is usually
  `{ ...; }`). Defining it has status 0; the definition takes effect when it is
  executed and replaces an earlier one, even while that one runs. Calling
  `NAME ARG...` sets `$1`, `$2`, ... and `$#` for the body and restores them
  afterwards; `$0` is unchanged. Command lookup order is: special builtins
  (`.`, `:`, `break`, `continue`, `eval`, `exec`, `exit`, `logout`, `export`,
  `readonly`, `return`, `set`, `shift`, `times`, `trap`, `unset`, which cannot
  be redefined), functions, the regular builtins
  (`cd`, `command`, `local`, `true`, `false`, `test`, `[`, `jobs`, `fg`, `bg`,
  `wait`), then `PATH`. A regular builtin is used even when `PATH` has no
  program of that name (POSIX expects a `PATH` search first).
  Calls nest at most 256 deep (status 1 beyond that).
- **`return [N]`** ends the function with status `N` (0–255) or the last status;
  outside a function it is an error (status 1). **`local NAME[=VALUE]...`**
  gives variables dynamic scope: the previous value and export state are restored
  when the function returns, and functions called meanwhile see the local value.
  A variable newly declared local without a value is unset; declaring it local
  again in the same call keeps its value. `local` outside a function is a usage
  error (status 2).
- **`cd [DIRECTORY | -]`** changes the working directory; without an operand it
  uses `$HOME`, and `-` goes to `$OLDPWD` and prints the new directory. Slopsh
  sets `PWD` to the physical directory (`getcwd` after `chdir`; symbolic links
  are resolved) and `OLDPWD` to the previous `PWD`. Errors give status 1, extra
  operands status 2. `CDPATH` is not used.
- **Here-documents** `[n]<<WORD` and `[n]<<-WORD` feed the lines after the
  current command, up to a line consisting of the delimiter, to descriptor `n`
  (default 0). With `<<-` leading tabs are removed from each body line and from
  the delimiter line. If any part of `WORD` is quoted or escaped, the body is
  used as written; otherwise `$NAME`, `${NAME}`, special parameters and `$(...)`
  are expanded each time the redirection is applied (each function call, each
  loop iteration), and a backslash escapes only `$`, backquote, backslash and
  newline (a backslash-newline joins lines). Quotes have no special meaning in a
  body. Several here-documents on one line are read in order. A missing
  delimiter is a syntax error, and so is a here-document inside `$(...)` whose
  body would follow the closing `)` (POSIX allows that form); Slopsh writes the expanded body into an anonymous
  memory file (`memfd_create`), so bodies of any size cannot block.
- **`true`** and **`false`** ignore their operands and have status 0 and 1.
- **`test EXPRESSION`** and **`[ EXPRESSION ]`** evaluate a condition: status 0
  true, 1 false, 2 usage error (`[` also needs a final `]`). As in POSIX, the
  number of arguments decides how they are read, so an operand that looks like an
  operator (`-n`, `!`, `=`) still works in its place:
  0 arguments false; 1 true if not empty; 2 `! X` or a unary operator;
  3 a binary operator, else `! X Y`, else `( X )`; 4 `! X Y Z` or `( X Y )`.
  More than four arguments (the obsolescent `-a`, `-o` and nesting) is a usage
  error: combine tests with `&&`, `||` and `!` instead. A usage error is only a
  false condition for `if`; the script continues.
  - Strings: `-n S`, `-z S`, `S1 = S2`, `S1 != S2`, `S1 < S2`, `S1 > S2` (byte
    order; Slopinux has only the C locale; quote `<` and `>`).
  - Integers: `-eq -ne -gt -ge -lt -le` on optionally signed decimal 64-bit
    integers; anything else, including empty text, overflow and leading or
    trailing blanks (`' 1'`, which many other shells accept), is a usage error.
  - Files: `-e` exists, `-f` regular, `-d` directory, `-c`/`-b` character/block
    device, `-p` FIFO, `-S` socket, `-h`/`-L` symbolic link (not followed),
    `-s` larger than zero, `-u`/`-g` set-user/group-ID, `-r`/`-w`/`-x` access
    allowed for the real user (`access(2)`; root passes `-r` and `-w` on any
    file; POSIX asks for the effective user, which differs only in a set-ID
    program), `-t FD` a terminal. `F1 -ef F2` same file, `F1 -nt F2`/`F1 -ot F2`
    modification time newer/older (to the nanosecond; a missing file counts as
    older than an existing one). Every file operator except `-h`/`-L` follows
    symbolic links. A missing file is false, not an error.
  - The same commands may also become Slopbox programs later, for callers
    outside the shell ([D-029](DECISIONS.md#d-029--true-false-and-test-are-slopsh-builtins-first)).

## Background jobs, job control and traps

- **`LIST &`** runs an and-or list asynchronously (like `;`, `&` ends the list, so
  `a && b &` puts both in the background). Its status is 0 and **`$!`** is the
  process ID of the job (the command itself for a lone simple command, otherwise
  the shell process running the list); `$!` is empty before the first `&`. In a
  script (no job control), the job reads `/dev/null` unless it redirects its
  input, and ignores SIGINT and SIGQUIT.
- **`wait [JOB | PID...]`** waits for the given jobs (or all) to end and returns
  the last one's status: 127 for an unknown or already collected one, 0 with no
  operands. A trapped signal interrupts it with 128 + the signal number, and the
  trap runs right after.
- **`jobs [-l | -p] [JOB...]`** lists jobs as `[N] C STATE COMMAND`: `C` is `+` for
  the current job, `-` for the previous one; `STATE` is `Running`,
  `Stopped (SIGTSTP)` (the stopping signal), `Done`, `Done(N)` or
  `Terminated (SIGNAME)`. `-l` adds the process ID, `-p` prints only the process
  group (or process) ID. Finished jobs are forgotten once listed.
- **Job specs:** `%N`, `%%`/`%+`/`%` (current), `%-` (previous), `%TEXT` (a command
  starting with TEXT) and `%?TEXT` (containing it). An ambiguous or missing job is
  an error (status 1).
- **Job control** is on in an interactive shell that owns its terminal (otherwise
  Slopsh prints `slopsh: no job control: ...` and runs without it). Each job gets
  its own process group; the foreground one owns the terminal. **Ctrl-C** ends the
  foreground job and abandons the rest of the typed line (status 130); at the
  prompt it drops the line being typed; in a loop of builtins it stops the loop.
  **Ctrl-Z** stops the foreground job (status 128 + 20) and prints
  `[N] + Stopped (SIGTSTP) COMMAND`. **`fg [JOB]`** continues a job in the
  foreground (printing its command, restoring its terminal modes) and returns its
  status; **`bg [JOB]`** continues it in the background and prints `[N] COMMAND &`.
  A background job that reads the terminal stops with SIGTTIN. Before each prompt,
  jobs that ended or stopped are reported. Without job control, `fg` and `bg` fail
  with status 1. The shell restores its own terminal modes after a job stops or
  ends.
- **`trap [ACTION CONDITION...]`** (a special builtin) sets the commands to run
  when a signal arrives: `CONDITION` is `EXIT` (or `0`), a signal name with or
  without `SIG` (`INT`, `SIGTERM`), or a number. `ACTION` `-` restores the default,
  `''` ignores the signal (also for the commands the shell starts); if the first
  operand is a number, every operand is reset. Without operands, `trap` lists the
  traps as `trap -- 'ACTION' NAME` lines that can be read back. Actions run between
  commands, never in the middle of one: after the foreground command or pipeline
  that was running ends, at the prompt, or when `wait` is interrupted. `$?` inside
  an action is the status before it, and is restored afterwards unless it calls
  `exit`. The EXIT action runs when the shell exits (end of input or `exit`); the
  exit status stays unless the action calls `exit N`. Subshells, pipeline stages and
  background jobs start with no actions (ignored signals stay ignored) and run an
  EXIT trap only if they set one. KILL and STOP cannot be trapped; an unknown
  signal is an error (status 1) and the other operands are still set. A signal
  ignored when a script started cannot be trapped or reset, except SIGCHLD, which
  Slopsh always resets so it can wait for its commands; `trap '' CHLD` is recorded
  but does not ignore SIGCHLD. A CHLD action runs once for each child of the shell,
  not for the children of the action itself; a background job that ends or stops
  while the action runs makes it run once more.
- At most 1,024 unfinished jobs: beyond that `&` prints
  `slopsh: too many unfinished jobs (1024)`, fails with status 1 and starts nothing.
- **An interactive shell** ignores SIGTERM and SIGQUIT (and SIGTSTP, SIGTTIN,
  SIGTTOU) unless they are trapped. A trapped SIGINT runs its action and, at the
  prompt, still drops the line being typed; `trap '' INT` makes Ctrl-C do nothing
  at the prompt, and commands started afterwards ignore it too.
- **Not supported** (D-030): a `kill` builtin (`kill %1`); job listings in a
  subshell; `trap -p`; SIGHUP to jobs when the shell exits; waiting for a stopped job.

## Lists, command substitution, globbing and multiline input

```sh
version=$(slopbox uname -r)
slopbox grep -F ready status.txt && printf 'ready\n' || printf 'waiting\n'
for_review=$(slopbox ls src/*.c |
    slopbox wc)
printf '%s\n' "kernel $version" src/[a-m]*.c
```

- **`&&` and `||`** run the next pipeline only if the previous status was 0
  (`&&`) or nonzero (`||`). They have equal precedence and group from the left,
  so `false || a && b` runs `a` and then `b` if `a` succeeds. A skipped pipeline
  keeps the previous status. Newlines and comments may follow either operator.
- **`$(list)`** runs `list` in a forked copy of the shell whose stdout is a pipe,
  and substitutes the output with every trailing newline removed. The body is a
  complete command list: it may span lines and contain quotes, pipes and further
  `$(...)`, up to 16 levels deep. Variable changes and `exit` inside the body
  affect only that copy; its stdin and stderr are the shell's. The result is
  part of the surrounding word: it is not split into fields and not globbed, and
  `$(cmd)` on its own is one argument even when empty (so as a command name it
  gives the 127 "empty command name" error). Output containing a NUL byte, or
  more output than fits in the command's 131,072-byte argument space, fails the
  command with status 1 without running it. In a command with no command name
  (only assignments and redirections), the status is that of the last command
  substitution when the assignments succeed: `x=$(false)` sets `$?` to 1.
- **Pathname expansion** applies to the unquoted `*`, `?` and `[...]` written
  in a command's words. `*` matches any bytes, `?` one byte, and `[...]` one
  byte from a set of bytes, ranges (`a-z`, by byte value) and classes such as
  `[:alpha:]`, `[:digit:]`, `[:space:]`; `[!...]` negates it, and a `[` with no
  closing `]` is an ordinary byte. Matching is byte-wise as in the C locale and
  never crosses `/`. A name starting with `.` is matched only by a pattern
  starting with a literal `.`, and `.` and `..` are never results. Matches are
  sorted by byte value of the full path. **A word matching nothing stays as
  written**, as in POSIX. Quoted or escaped pattern characters and characters
  produced by `$x` or `$(...)` are always literal. Assignment values and
  redirection operands are never globbed. Unreadable or missing directories
  give no matches.
- **Multiline input:** a command continues onto the next physical line when a
  quote is still open, a line ends with a backslash (the backslash-newline pair
  is removed, outside single quotes), a line ends with `|`, `&&` or `||`, or a
  `$(` is still open. Newlines inside quotes are kept. On a terminal the
  continuation prompt is `> `. If the input ends inside a command, the shell
  reports the error (for an unclosed quote or `$(`, at its opening position) and
  exits with status 2. A syntax error discards the whole command, all its lines;
  an earlier command on a separate line has already run.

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

## Prefix assignments, `readonly`, `exec` and `command`

Stage 5 #13, first part (D-033, D-034).

```sh
LC_ALL=C sort file          # LC_ALL only in sort's environment
readonly CONFIG=/etc/app    # can no longer be changed or unset
exec 3>>log; printf 'started\n' >&3   # fd 3 stays open in the shell
command -v slopbox          # how a name would be found
exec /bin/server            # replace the shell
```

- **Prefix assignments** (`NAME=VALUE ... command`): the leading `NAME=VALUE` words
  of a simple command are assignments; once a word is not one, the rest are
  arguments (`env x=1` passes `x=1`). They are expanded left to right after the
  command's other words and after its redirections, so `a=1 b=$a cmd` gives
  `b=1` to `cmd`, and `x=$(cat) cmd <file` reads `file`. Their effect depends on
  what the command turns out to be (D-034):
  - a program: they are in its environment only, and the shell's variables are
    unchanged. A prefix `PATH` is used for the program's own `PATH` search.
  - a function or regular builtin: they are set and exported while it runs, then
    the previous value and export state come back, even if the function changed
    them (`HOME=/tmp cd` changes to `/tmp`; `HOME` is restored).
  - a special builtin: they stay set in the shell, not exported (`x=1 :` sets `x`).
  - no command name left (`x=1 "$@"` with no parameters): as an assignment-only
    command.
- **`readonly [-p]`** lists the readonly variables as `readonly NAME='VALUE'`
  lines (or `readonly NAME` for an unset one) that the shell can read back, in
  the order they were marked. **`readonly NAME[=VALUE]...`** (a special builtin)
  sets the value if one is given and marks the name; the mark cannot be removed.
  A readonly name may be marked again and exported (`export NAME` keeps the
  value), but not set, unset, made `local` or used as a `for` variable.
  - Setting it with an assignment (`NAME=x`, a prefix assignment, `for NAME`) is
    a *variable assignment error*: the command does not run, and a
    non-interactive shell exits with status 1 (its EXIT trap runs); an
    interactive shell reports it and continues (XCU 2.8.1).
  - Changing it through a builtin (`unset`, `export NAME=x`, `local`, `readonly
    NAME=x`, `cd` with a readonly `PWD` or `OLDPWD`) fails with status 1 and the
    script continues.
  - A name made readonly while it is `local` in a function call, or while it
    holds a prefix assignment, loses the mark when the call ends and its old
    value comes back: the readonly variable was the temporary one.
  - Usage errors (`readonly -x`, `readonly -p NAME`, an invalid name) give
    status 2.
- **`exec [--] [COMMAND [ARGUMENT...]]`** (a special builtin). Without a command,
  its redirections stay in effect in the shell (`exec 3>file`, `exec >log`,
  `exec 3>&-`) and its prefix assignments stay set, like `x=1 :` (through
  `command`, which removes its special properties, they do not); if one of the
  redirections fails, the earlier ones are undone (all or nothing). With one, the
  program found through `PATH` (functions and builtins are not looked up)
  replaces the shell: the redirections and the prefix assignments, exported,
  apply to it; EXIT traps do not run; ignored signals stay ignored, and the
  signals the shell only blocked return to their defaults. If it cannot be run,
  a non-interactive shell exits with 127 (not found) or 126 (not executable),
  running its EXIT trap; an interactive shell reports the error and keeps
  running with its descriptors and variables as they were. A redirection error
  ends a non-interactive shell like any special builtin's.
- **`command [-p] NAME [ARGUMENT...]`** (a regular builtin) runs `NAME` without
  looking up functions. A special builtin run this way loses its special
  properties: a redirection error does not end the shell and prefix assignments
  are temporary (`x=1 command :` leaves `x` unset). `-p` searches the default
  `PATH`, `/bin:/usr/bin`, instead of `$PATH`. With no `NAME` it does nothing
  (status 0). `command NAME` not found is status 127.
- **`command -v NAME...`** prints how each name would be found, in the lookup
  order: a reserved word, special builtin, function or regular builtin as its
  name, a program as the path name found through `PATH` (or `NAME` itself when it
  contains `/` and is an executable regular file). **`command -V NAME...`** says
  the same as a sentence (`cd is a shell builtin`, `ls is /bin/ls`). A name
  found nowhere gives status 1 and, with `-V`, a "not found" message. An unknown
  option or a missing `NAME` with `-v`/`-V` is a usage error (status 2).

## `set`, `shift`, `eval`, `.` and `times`

Stage 5 #13, second part (D-033, D-035).

```sh
set -- "$@" extra           # append a positional parameter
while [ "$#" -gt 0 ]; do printf '%s\n' "$1"; shift; done
eval "last=\${$#}"          # build a command, then run it
. ./lib.sl                  # run a file in this shell
```

- **`set -- ARG...`** replaces the positional parameters (`$1`..., `$#`, `$@`);
  `set --` removes them all, and `set ARG...` does the same when the first `ARG`
  does not start with `-` or `+`. Inside a function the change lasts until the
  function returns; the caller's parameters are then back. **`set`** alone lists
  every variable (shell and exported) as `NAME='VALUE'`, sorted by byte value, in
  a form the shell reads back; inherited names that are not valid variable names
  are left out. Options are described in the next section.
- **`shift [N]`** removes the first `N` positional parameters (default 1; 0 is
  allowed). More than `$#` is an error (status 1, nothing removed); a non-number
  is a usage error (status 2). In a function it changes only the function's own.
- **`eval [ARG...]`** joins its arguments with single spaces and runs the result
  as commands in the current shell, so variables, functions, `break`, `return`
  and `exit` work as if typed there. No arguments or only empty ones give status 0;
  otherwise the status is the last command's. A syntax error is reported as
  `slopsh: eval: MESSAGE`; it ends a non-interactive shell with status 2 (the EXIT
  trap runs) and returns 2 at the prompt.
- **`. FILE`** reads `FILE` and runs its commands in the current shell, one
  complete command at a time like a script (the `# slopsh-version: 1` marker may
  be on its first line). A `FILE` without `/` is searched for in `PATH` (only
  there) as a readable regular file. The status is the last command's, 0 for a
  file without commands. **`return [N]`** at the file's own level ends it with
  that status. `FILE` not found is status 1 and the script continues; `.` without
  exactly one operand is a usage error (status 2). A syntax error in the file is
  reported with the file's name, line and column and ends a non-interactive shell
  with status 2. Files nest at most 64 deep ("nested too deeply", status 1, like
  the other depth limits).
- **`times`** prints the user and system CPU time of the shell, then of its
  finished children, as `0m0.010000s 0m0.000000s` lines (XCU's `%dm%fs`; the
  clock counts hundredths). An operand is a usage error (status 2).

## Shell options: `set -e`, `-u`, `-x` and the rest

Stage 5 #13, third part (D-033, D-036).

```sh
#!/bin/slopsh -eu
set -o pipefail             # a pipeline fails if any stage fails
set -x                      # trace commands on stderr
case $- in *e*) printf 'errexit is on\n' ;; esac
```

`set -L` turns option *L* on and `set +L` off; letters combine (`set -eu`). Each
also has a name for `set -o NAME`/`set +o NAME`. `set -o` alone lists the options
as `NAME on|off`; `set +o` alone prints `set -o NAME`/`set +o NAME` lines that
restore them when read back. `set -` turns `-v` and `-x` off; options may be
followed by `--` and operands (`set -e -- a b`). **`$-`** expands to the letters
of the options that are on, in the order `abCefhmnuvx`, then `i` in an
interactive shell. The shell takes the same options when started (`slopsh -eu
script`, `slopsh -o pipefail -c '...'`, `#!/bin/slopsh -e`). An unknown option
or name is a usage error (status 2; at startup, before anything runs).

| Option | Name | Effect |
|---|---|---|
| `-a` | `allexport` | Every variable that is assigned is exported (including `for` and `local` variables). |
| `-b` | `notify` | A background job that ends while the shell waits at the prompt is reported at once, and the prompt is shown again. |
| `-C` | `noclobber` | `>` fails with "File exists" on an existing regular file; `>\|` overwrites anyway. Devices such as `/dev/null` are allowed. |
| `-e` | `errexit` | A pipeline that fails ends the shell with its status (the EXIT trap runs), except in the condition of `if`, `while` or `until`, after `!`, before `&&`/`\|\|` and inside anything those run (functions included). A compound command other than `( ... )` ends the shell only when its own redirection fails (its body did not run). Background lists apply it in their own process. |
| `-f` | `noglob` | No pathname expansion: `*`, `?`, `[` stay literal. |
| `-h` | — | Accepted; no effect (Slopsh searches `PATH` on every call). |
| `-m` | `monitor` | Job control (on by default in an interactive shell on a terminal). `set +m` runs commands in the shell's own process group; `fg`, `bg` and Ctrl-Z then do nothing. `set -m` needs the terminal (status 1 otherwise). |
| `-n` | `noexec` | Commands are read and checked for syntax, not run. Ignored by an interactive shell. |
| `-u` | `nounset` | Expanding an unset variable, positional parameter or `$!` is an error ("NAME: parameter not set"), which ends a non-interactive shell with status 1. `$@`, `$*` and set but empty variables are fine. |
| `-v` | `verbose` | Each input line is written to stderr as it is read. |
| `-x` | `xtrace` | Before each simple command runs, `PS4` (default `+ `) then its assignments and words are written to stderr, quoted where needed. |
| — | `ignoreeof` | An interactive shell does not leave on end-of-file (Ctrl-D) and says to use `exit`; the tenth in a row leaves. |
| — | `nolog` | Do not record commands in interactive history while this option is on. |
| — | `pipefail` | A pipeline's status is that of the last stage that failed, or 0. |
| — | `vi` | Not implemented yet (Stage 5 #8, the line editor): `set -o vi` is a usage error; `set +o vi` is accepted. |

## Parameter operators and tilde expansion

Stage 5 #13, fourth part (D-033, D-037).

```sh
out=${OUTPUT:-build}            # a default
: "${PREFIX:=/usr}"             # a default that is also assigned
: "${CONFIG:?CONFIG must be set}"
printf '%s\n' "${file%.*}" "${path##*/}" "${#name}"
cd ~/src; ls ~admin
```

- **`${NAME:-word}`** gives the value, or `word` if `NAME` is unset or empty;
  **`${NAME-word}`** only if unset. **`${NAME:=word}`/`${NAME=word}`** do the
  same and assign `word` to the variable (positional and special parameters cannot
  be assigned: an error). **`${NAME:?word}`/`${NAME?word}`** report `word` (or
  "parameter null or not set") as an error instead: in a script the shell exits
  with status 1, at the prompt the command fails. **`${NAME:+word}`/`${NAME+word}`**
  give `word` if the parameter is set (and not empty, with `:`), else nothing.
  `NAME` may be a variable, a positional parameter (`${10:-x}`) or a special one
  (`${@:-none}`, `${?:-}`). `word` is expanded only when it is used; it may hold
  blanks, quotes, `$...`, `$(...)` and newlines, and ends at the matching
  unquoted `}` (`\}` and `"}"` are literal). `${...}` words nest at most 100
  deep (more is a syntax error, "expansions nested too deeply"). Inside double quotes and
  here-documents the word is quoted too: `"${x:-'q'}"` gives `'q'`, and `*` in it
  is not a pattern.
- **`${#NAME}`** is the length of the value in bytes (`${#@}`, `${#*}` are `$#`).
- **`${NAME%pattern}`/`${NAME%%pattern}`** remove the shortest/longest suffix
  matching `pattern`; **`${NAME#pattern}`/`${NAME##pattern}`** a prefix. The
  pattern is written like a glob (`*`, `?`, `[...]`), with quoted parts literal,
  also inside double quotes (`"${f%.*}"` works). Matching is by bytes. An expanded
  value inside the pattern is literal: `${f#$p}` removes the text of `$p`, not a
  match of it (D-027).
- **`set -u`** does not apply to `-`, `=`, `?` and `+`; it does to `${#NAME}`,
  `%` and `#`.
- **Tilde expansion**: an unquoted `~` at the start of a word, of an operator's
  word (`${x:-~/a}`), or in an assignment at the start of the value (after the
  first `=`) or after an unquoted `:` (`PATH=~/bin:~/sbin cmd`; `x=a=~` keeps
  its `~`), up to the first `/` (or `:` in an assignment), becomes `$HOME`; `~NAME`
  becomes the home directory of user `NAME` from `/etc/passwd`. Any quoting in
  the prefix (`"~"`, `\~`, `~"/a"`), an unset `HOME` or an unknown user leaves it
  as written. The result is never a pattern. Arguments that look like
  assignments (`export P=~/bin`) are not assignments: only their leading `~`
  expands.

## Arithmetic expansion `$((...))`

Stage 5 #13, fifth part (D-033, D-038).

```sh
i=0; while [ "$i" -lt 3 ]; do i=$((i + 1)); done
printf '%d MiB\n' $(( bytes >> 20 ))
: $(( total += size ))
```

- **`$((expression))`** is replaced by the value of `expression`, a C-like
  integer expression on signed 64-bit numbers. The text is first expanded as in
  double quotes (`$x`, `${...}`, `$(...)`, nested `$((...))`, quote removal),
  then evaluated.
- Numbers: decimal, octal with a leading `0` (`010` is 8), hexadecimal with `0x`.
  A variable named without `$` (`$((x + 1))`) must hold such a number,
  optionally signed and surrounded by blanks; unset or empty counts as 0.
- Operators, from highest to lowest precedence: `( )`; unary `+ - ~ !`; `* / %`;
  `+ -`; `<< >>`; `< <= > >=`; `== !=`; `&`; `^`; `|`; `&&`; `||`; `?:`; and the
  assignments `= *= /= %= += -= <<= >>= &= ^= |=` to a variable name, which set
  the variable and give its new value. Comparisons and `!`, `&&`, `||` give 1 or
  0. `&&`, `||` and `?:` do not evaluate the side they skip. `$(( ))` is 0.
- **Errors** end a script with status 1 (the EXIT trap runs) and fail the command
  at the prompt: overflow, division or remainder by zero, a shift count outside
  0..63, an invalid number, a variable that is not a number, assigning a readonly
  variable, a malformed expression, and `++`, `--` or `,`, which Slopsh does not
  support. With `set -u`, naming an unset variable is an error.
- `$((` always starts arithmetic; write `$( (cmd) )` for a command substitution
  that begins with a subshell. A missing `))` asks for more input.

## `read`, `umask` and `getopts`

Stage 5 #13, sixth part (D-033, D-039).

```sh
while read -r name size rest; do printf '%s is %s\n' "$name" "$size"; done <list
umask 027
while getopts vo: option; do
    case $option in v) verbose=1 ;; o) output=$OPTARG ;; ?) exit 2 ;; esac
done
shift $((OPTIND - 1))
```

- **`read [-r] [-d DELIM] NAME...`** reads one line from standard input (up to
  `DELIM`, a newline by default; `-d ''` stops at NUL) and assigns it. The line is
  split at spaces, tabs and newlines (Slopsh has no `IFS`, D-027): each `NAME` but
  the last gets one field; the last gets the rest of the line, with its own blanks
  kept and trailing blanks removed; extra `NAME`s become empty. Without `-r`, a
  backslash protects the next byte (`a\ b` is one field; with `-d :`, `\:` is a
  plain `:`) and a backslash-newline is removed, joining the lines, also with `-d`.
  NUL bytes are dropped, escaped or not. Status 0; 1 at end of
  file (a partial last line is still assigned); 2 for a usage error, a read error,
  a readonly `NAME` or a line over 1 MiB. `read` takes one byte at a time, so the
  rest of the input stays for the next command. At the prompt, Ctrl-C cancels it
  (status 130).
- **`umask`** prints the file-mode creation mask as four octal digits; **`umask -S`**
  as `u=rwx,g=rx,o=rx` (the permissions *kept*). **`umask MASK`** sets it from an
  octal number up to `0777` or a chmod-style symbolic mode applied to the kept
  permissions (`u=rwx,g=rx,o=`, `g+w`, `a-x`, `o=u`). An invalid mask is status 1,
  a usage error 2. Children inherit the mask.
- **`getopts OPTSTRING NAME [ARG...]`** parses options from `ARG...` or the
  positional parameters, one per call: it sets `NAME` to the option letter and
  `OPTARG` to its argument (letters followed by `:` in `OPTSTRING` take one, joined
  `-ofile` or separate `-o file`), and `OPTIND` to the index of the next word.
  Grouped options (`-ab`) work. At the end (`--`, a word not starting with `-`, or
  no more words) it returns 1 with `NAME` set to `?`. An unknown option or a
  missing argument sets `NAME` to `?` and prints a message; with a leading `:` in
  `OPTSTRING` it prints nothing and sets `OPTARG` to the letter (and `NAME` to `:`
  for a missing argument). Setting `OPTIND=1` starts over. `OPTIND` is 1 when the
  shell starts. An invalid `OPTIND` or a usage error is status 2.

## POSIX conformance (XCU chapter 2)

Slopsh claims no full POSIX conformance. The table lists the behaviours of the
POSIX shell command language (XCU chapter 2, POSIX.1-2024) that Slopsh follows,
each with the test that checks it; tests are in `tests/slopsh/test_slopsh.py`
(`make slopsh-test`) unless marked *console* (`make run-test-slopsh`, QEMU).
Expected results are written in the tests, never taken from a host shell. The
deviations below the table are deliberate or not yet implemented; each has its
reason.

| XCU | Behaviour Slopsh follows | Test |
|---|---|---|
| 2.2.1 | A backslash outside quotes keeps the next character literal; backslash-newline joins lines | `test_words_quotes_and_utf8`, `test_multiline_input` |
| 2.2.2 | Single quotes keep every character literal, including `$` and `\` | `test_words_quotes_and_utf8`, `test_expansion_preserves_arguments_and_does_not_reparse` |
| 2.2.3 | Double quotes keep characters literal except `$` and `\` before `$`, `` ` ``, `"`, `\`, newline | `test_words_quotes_and_utf8`, `test_expansion_preserves_arguments_and_does_not_reparse` |
| 2.3 | `#` starts a comment only at the start of a word; `;` and other operators end words | `test_comment_and_semicolon_boundaries` |
| 2.4 | Reserved words are recognised only unquoted and in command position | `test_reserved_words_only_unquoted_in_command_position`, `test_if_elif_else` |
| 2.5.1 | Positional parameters `$1`…; `${10}` for ten and above; `$10` is `$1` then `0` | `test_positional_and_special_parameters` |
| 2.5.2 | `$@` gives one field per parameter (none when there are none), `"$*"` one field | `test_all_positional_parameters` |
| 2.5.2 | `$#`, `$?`, `$$`, `$0` (unchanged in functions), `$!` (empty before the first `&`) | `test_positional_and_special_parameters`, `test_functions`, `test_background_lists_and_last_pid` |
| 2.5.3 | `PATH` search (empty component is the current directory), `HOME`, `PWD`, `OLDPWD` | `test_local_path_and_empty_path_component`, `test_cd` |
| 2.6.1 | Tilde expansion at a word's start and after `=`/`:` in assignments: `HOME`, `/etc/passwd`, quoted prefixes kept | `test_tilde_expansion` |
| 2.6.2 | `$name` and `${name}`; unset names expand to nothing | `test_representative_posix_subset`, `test_assignment_order_and_environment` |
| 2.6.2 | `${x:-w}`, `${x-w}`, `${x:=w}`, `${x=w}`, `${x:?w}`, `${x?w}`, `${x:+w}`, `${x+w}`; only the needed word is expanded | `test_parameter_defaults_and_alternatives`, `test_parameter_assign_and_error`, `test_parameter_operator_syntax_errors` |
| 2.6.2 | `${#x}`, `${x%p}`, `${x%%p}`, `${x#p}`, `${x##p}`; also in here-documents and `case` | `test_parameter_length_and_patterns`, `test_parameter_operators_in_here_documents_and_case`, `test_parameter_operators_with_nounset` |
| 2.6.4 | `$((...))`: expanded as in double quotes, then evaluated with C precedence on signed 64-bit integers; constants in three bases; variables by name; assignment operators; short-circuit `&&`, `\|\|`, `?:` | `test_arithmetic`, `test_arithmetic_variables_and_assignments`, `test_arithmetic_errors`, `test_arithmetic_in_other_contexts` |
| 2.6.3 | `$(...)` runs in a subshell; trailing newlines are removed; its status is used by an assignment-only command | `test_command_substitution`, `test_command_substitution_statuses` |
| 2.6.6 | Pathname expansion of unquoted `*`, `?`, `[...]` (ranges, `!`, classes) in sorted order; a leading `.` must be matched explicitly; a word without a match stays as written | `test_glob_wildcards_brackets_and_order`, `test_glob_hidden_names_and_dot_entries`, `test_glob_without_a_match_keeps_the_word` |
| 2.6.7 | Quote removal | `test_words_quotes_and_utf8` |
| 2.7 | Redirections `<`, `>`, `>\|`, `>>`, `n<&m`, `n>&m`, `n>&-`, applied left to right; a failed redirection fails the command | `test_redirect_files_and_pipeline_precedence`, `test_descriptor_redirections_are_applied_in_order` |
| 2.7.4 | Here-documents `<<` and `<<-` (tabs removed); a quoted delimiter disables expansion; several per line in order | `test_here_documents`, `test_here_document_errors` |
| 2.8.1 | A syntax error runs nothing of that command; a redirection error on a special builtin ends a non-interactive shell; an interactive shell continues | `test_syntax_error_prevents_execution_of_that_line`, `test_bad_redirection_on_special_builtin_stops_noninteractive_input`, `test_prompt_and_recovery_on_a_pty` |
| 2.8.1 | A variable assignment error (assigning a readonly variable) runs nothing of that command and ends a non-interactive shell; an interactive shell continues | `test_prefix_assignment_errors`, `test_readonly_errors`, `test_interactive_exec_failure_and_readonly_keep_the_shell` |
| 2.8.2 | Exit status 127 for a command not found, 126 for one not executable (the `PATH` search continues past `EACCES`), 128 + n for a command ended by signal n | `test_statuses`, `test_path_search_continues_after_eacces`, `test_wait_reports_signal_status` |
| 2.9.1 | Command search: special builtins, then functions, then regular builtins, then `PATH` | `test_functions`, `test_function_definitions_and_scope`, `test_path_search_continues_after_eacces` |
| 2.9.1 | Assignments are not exported unless `export`ed; exported variables reach commands | `test_assignment_order_and_environment` |
| 2.9.1 | Prefix assignments are expanded in order after the other words and the redirections; a program gets them in its environment only, a regular builtin only while it runs, a special builtin keeps them in the shell; with no command name they apply to the shell | `test_prefix_assignments`, `test_command` |
| 2.9.2 | A pipeline's status is its last command's; `!` negates it; stages run concurrently in subshells | `test_pipeline_streams_and_status`, `test_negation` |
| 2.9.3 | `&&` and `\|\|` have equal precedence, left to right; `;` and newline run in sequence | `test_and_or_lists` |
| 2.9.3 | `&` runs an and-or list asynchronously with status 0; without job control it ignores SIGINT/SIGQUIT and reads `/dev/null` | `test_background_lists_and_last_pid`, `test_background_without_job_control` |
| 2.9.4 | `( list )` in a subshell, `{ list; }` in the current shell | `test_subshells_and_groups` |
| 2.9.4 | `for` with and without `in` (positional parameters); status 0 when the list is empty | `test_for_loops` |
| 2.9.4 | `case` with `\|`, an optional `(` and quoted patterns | `test_case` |
| 2.9.4 | `if`/`elif`/`else`, `while`, `until` with their statuses; `break n`, `continue n` | `test_if_elif_else`, `test_while_until_break_continue`, `test_while_break_status` |
| 2.9.5 | Functions: positional parameters set and restored, `return [n]`, recursion, redefinition while running | `test_functions`, `test_function_definitions_and_scope`, `test_local_and_return` |
| 2.10 | Compound commands, pipelines and lists span lines; the shell asks for more input | `test_multiline_input`, `test_compound_commands_span_lines_and_prompt`, `test_continuation_prompt_on_a_pty` |
| 2.11 | A trap runs after the foreground command; `wait` is interrupted by a trapped signal; traps are reset (ignored signals kept) in subshells and commands | `test_trap_runs_between_commands`, `test_wait_is_interrupted_by_a_trapped_signal`, `test_trap_ignore_reset_and_listing`, `test_trap_exit` |
| 2.11 | An interactive shell ignores SIGTERM and SIGQUIT; with job control, SIGINT and SIGTSTP reach only the foreground job | `test_interactive_shell_ignores_sigterm_and_sigquit`, `test_interactive_ctrl_c`, `test_interactive_job_control`, *console* |
| 2.12 | Subshells, pipeline stages and `$(...)` cannot change the shell's variables or directory | `test_subshells_and_groups`, `test_pipeline_streams_and_status` |
| 2.13 | Pattern matching for globs and `case`: `*`, `?`, brackets, `!`, ranges, classes, backslash escapes | `test_case`, `test_glob_wildcards_brackets_and_order` |
| 2.14 | Special builtins `.`, `:`, `break`, `continue`, `eval`, `exec`, `exit`, `export`, `readonly`, `return`, `set`, `shift`, `times`, `trap`, `unset`; they cannot be redefined as functions | `test_statuses`, `test_while_until_break_continue`, `test_function_definitions_and_scope`, `test_trap_errors`, `test_readonly_errors` |
| 2.14 | `readonly NAME[=VALUE]`, `readonly -p` listing that can be read back; a readonly variable cannot be set or unset | `test_readonly`, `test_readonly_errors` |
| 2.14 | `set -- ARG...`, `set ARG...` and `set --` replace the positional parameters (restored after a function); `set` lists variables, sorted, in a form read back by the shell | `test_set_operands`, `test_set_listing`, `test_set_errors` |
| 2.14 | `shift [n]`: `n` from 0 to `$#`; more is an error | `test_shift`, `test_shift_errors` |
| 2.14 | `eval` joins its arguments with spaces and runs them in the current shell; empty gives 0 | `test_eval`, `test_eval_errors` |
| 2.14 | `. file` runs a file in the current shell, searching `PATH` for a name without `/`; `return` ends it | `test_dot`, `test_dot_errors` |
| 2.14 | `times` prints shell and children times in `%dm%fs` format | `test_times` |
| 2.14 | `set -e` and its exemptions (conditions, `!`, and-or members, compound commands) | `test_set_errexit`, `test_interactive_options` |
| 2.14 | `set -u`, `-x` (with `PS4`), `-f`, `-C` and `>\|`, `-a`, `-o pipefail`, `-v`, `-n` | `test_set_nounset`, `test_set_xtrace`, `test_set_noglob_noclobber_allexport_pipefail`, `test_set_verbose_and_noexec` |
| 2.14 | `set -o`/`set +o` listings (the latter read back), `set -`, `$-`; `-m`, `-b`, `ignoreeof` in an interactive shell | `test_set_option_listing_and_dash`, `test_set_errors`, `test_interactive_options` |
| XCU sh | Invocation options: the `set` letters and `-o` names before `-c` or a script, also from a `#!` line | `test_invocation_options`, `test_invocation_option_errors` |
| 2.8.1 | A syntax error in `eval` or a `.` file ends a non-interactive shell; an interactive one continues | `test_eval_errors`, `test_dot_errors`, `test_interactive_eval_and_dot_syntax_errors_keep_the_shell` |
| 2.14 | `exec` without a command keeps its redirections; with one it replaces the shell (no EXIT trap); 127/126 when it cannot, ending a non-interactive shell | `test_exec`, `test_exec_errors`, `test_interactive_exec_failure_and_readonly_keep_the_shell` |
| 2.14 | `trap` actions, `''`, `-`, numeric reset, `EXIT`, listing that can be read back | `test_trap_runs_between_commands`, `test_trap_exit`, `test_trap_ignore_reset_and_listing`, `test_trap_errors` |
| XCU utilities | `cd` (`-`, `HOME`, `OLDPWD`), `test`/`[` (argument-count rules), `true`, `false`, `wait`, `jobs`, `fg`, `bg` and job IDs | `test_cd`, `test_test_argument_counts`, `test_test_strings_and_integers`, `test_test_files`, `test_true_and_false`, `test_wait_errors`, `test_jobs_without_job_control`, `test_interactive_job_control` |
| XCU utilities | `command` (skips functions, removes special builtin properties, `-p`, `-v`, `-V`) | `test_command`, `test_command_errors` |
| XCU utilities | `read` (`-r`, `-d`, backslash escapes and continuation, the last name takes the rest), `umask` (octal, symbolic, `-S`), `getopts` (grouped options, arguments, silent mode, `OPTIND` reset) | `test_read`, `test_read_errors`, `test_umask`, `test_umask_errors`, `test_getopts`, `test_getopts_errors` |
| — | All of the above together, run through a `#!/bin/slopsh -eu` line on the booted system | `test_posix_script`, *QEMU self-test* (`slopinit-selftest`) |

### Deviations from POSIX

Each is checked by `test_documented_deviations` unless another test is named.

- **No field splitting and no `IFS`** (D-027): `$x` and `$(cmd)` are one argument
  each, even when empty; `"$*"` joins with a space. Likewise unquoted `$@` and `$*`
  keep empty parameters as empty arguments, where POSIX deletes them
  (`test_all_positional_parameters`). Splitting is a common source of bugs, and
  without it a variable holding a file name with spaces is always safe.
- **Expansion results are never patterns** (D-027, D-028, D-037): `$x` holding
  `*` is not globbed, matches literally in `case` and in `${y#$x}`; a word that
  `$@` turns into several arguments is not globbed. Same reason: text from variables and commands is data.
- **Not implemented** (outside Stage 5 #13, which closed with D-039; not planned):
  backquotes (use `$(...)`); the redirection `<>`; descriptors above 9;
  the utilities usually built in, such as `alias`, `kill`, `type`, `pwd` and
  `echo` (Slopbox provides `echo`, `kill`, `pwd` and `printf` as programs); the
  variables `PPID`, `LINENO`, `IFS`, `PS1`, `PS2`, `ENV`; the invocation options
  `-i` and `-s`. Each gives a syntax error or "not found" (127) rather than doing
  something else. `PS1`/`PS2` stay unsupported; the prompt is configured in
  `~/.slopsh.conf` instead (D-101).
- **A usage error in a special builtin other than `exit`** (for example
  `export bad-name=1`), or a failure such as `unset` of a readonly variable,
  `shift` past `$#` or a `.` file that is not found,
  reports status 2 (usage) or 1 and lets a script continue; POSIX says a
  non-interactive shell exits. Kept from Phase 1; a script can check `$?`.
  Assigning a readonly variable does end a non-interactive shell (XCU 2.8.1).
- **Readonly names** (D-034): `export NAME` on a readonly name that is unset is
  an error, because Slopsh has no exported-but-unset variables; a readonly mark
  set on a `local` variable or a prefix assignment ends with it.
  `test_readonly`, `test_readonly_errors`.
- **Shell options** (D-036, D-040): `set -o vi` is refused (the editor has no
  vi bindings); `-h` is accepted without effect; `PS4` is written
  without expansion; `set -b` reports at once only while the shell waits at the
  prompt; `ignoreeof` gives up after ten end-of-files in a row; `$-` has no `c`
  or `s`. With `set -u`, an unset parameter in a program's own redirections,
  here-documents or prefix assignments (expanded in its process) fails only that
  command instead of ending the script. `test_set_errors`, `test_set_nounset`,
  `test_set_xtrace`, `test_interactive_options`.
- **Parameter operators** (D-037): lengths and patterns count bytes (no locale);
  `~NAME` reads only `/etc/passwd`; `"${x:-~}"` is not tilde-expanded, and tilde
  expansion after `=` happens only in real assignments, not in arguments such as
  `export P=~/bin`. `test_parameter_length_and_patterns`, `test_tilde_expansion`.
- **Arithmetic** (D-038): overflow is an error rather than wrapping around;
  `++`, `--` (optional in XCU) and the comma operator are not supported; `$((`
  always starts arithmetic. `test_arithmetic_errors`,
  `test_arithmetic_in_other_contexts`.
- **`read` without `IFS`** (D-039): fields are split at spaces, tabs and newlines
  only; no `-p`, `-s`, `-n` or `-t` options. `test_read`.
- **`.` takes one operand** (D-035): `. FILE ARG...` is a usage error; POSIX has
  no arguments for `.`. `test_dot_errors`.
- **`command -v`** prints a program found through an empty `PATH` component as
  a relative name (POSIX asks for an absolute path name), and `command -p` uses
  `/bin:/usr/bin`, the Slopinux default, as the default `PATH`. `test_command`.
- **Regular builtins are found before the `PATH` search** (D-029), like `cd` in
  most shells; POSIX looks in `PATH` first for builtins it does not list as
  intrinsic. Checked by `test_true_and_false` (they work with no `PATH`).
- **`test`/`[`** (D-029): more than four arguments (the obsolescent `-a`, `-o`,
  nested parentheses) is a usage error; integers with blanks are rejected; `-r`,
  `-w`, `-x` check the real IDs (`access(2)`), which differ from the effective IDs
  only in set-ID programs, which Slopinux does not have. `test_test_errors`,
  `test_test_files`.
- **`cd` is physical only** (D-028): no `-L`/`-P` and no `CDPATH`; `PWD` is the
  resolved directory. Tracking `..` through symbolic links is avoided. `test_cd`.
- **A here-document inside `$(...)` must end before the `)`** (D-028), so the
  outer parser never inherits a pending body. `test_here_document_body_after_substitution_is_rejected`.
- **SIGCHLD** (D-030): it is reset to the default if ignored on entry, and
  `trap '' CHLD` does not ignore it, because with SIGCHLD ignored the kernel
  reaps children and no exit status could be reported. `test_trap_chld_ignore_keeps_waiting`.
- **Job control gaps** (D-030): no `kill` builtin, so no `kill %1`; `jobs` lists
  nothing in a subshell or pipeline stage; `trap` inside `$(...)` lists nothing;
  no SIGHUP to jobs when the shell exits; `wait` does not return for a stopped job;
  at most 1,024 unfinished jobs. `test_jobs_without_job_control`,
  `test_job_table_limit_and_many_job_operands`.
- **Limits**: 256 words and redirections per simple command, 4,096 arguments and
  131,072 bytes per expanded command, 16,384-byte lines, 65,536-byte commands, 100
  nested compound commands, 100 nested `${...}` words, 256 nested function calls,
  64 nested `.` files (see
  "Syntax and execution"). `test_limits_and_embedded_nul`,
  `test_nesting_limits_with_a_small_stack`, `test_eval_and_dot_nesting_with_a_small_stack`.
- **Extensions** (not deviations, but not POSIX): `local`, `logout` as a synonym for
  `exit`, the `# slopsh-version: 1` language marker, and the `.sl` script convention.
  `test_logout_builtin`.

## Architecture and Slopbox interface

The lexer validates words with the same quote scanner used at expansion time.
The parser builds a syntax tree (lists of pipelines; simple and compound
commands; word and redirection spans) in an arena owned by a reference-counted
*source* holding the command text; functions keep their source alive. The
evaluator expands those spans after parsing and passes argv to the process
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

### Phase 2 increment: text pipes and redirections (PR #20)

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

### Phase 2 increment: lists, command substitution, globbing and multiline input (Stage 5 #4)

The parser now reads a complete command across physical lines and builds the
same pipeline AST with a connector (`;`/newline, `&&`, `||`) per pipeline. The
word scanner validates a `$(...)` body by parsing it as a nested command list,
so quotes, comments and nested substitutions inside it are handled by the real
grammar rather than by counting parentheses. Expansion runs the body in a fork
(`slopsh/subst.c`) and, for command words, builds a parallel glob pattern in
which every quoted or expanded byte is escaped, so only pattern characters
written unquoted in the script act (`slopsh/glob.c`). See
[D-026](DECISIONS.md#d-026--stage-5-covers-slopsh-phases-1-2-and-5-phases-3-4-and-6-move-to-stage-10)
for scope and [D-027](DECISIONS.md#d-027--slopsh-command-substitution-globbing-and-multiline-input)
for the design choices.

`make slopsh-test` has 44 host tests; the 13 new ones cover glob wildcards,
brackets, classes, hidden names, ordering, absolute and multi-directory
patterns, no-match, quoting, the 4,096-argument limit, unreadable
directories and a 2,000-component pattern under a 1 MiB stack; command substitution output, nesting to the 16-level limit,
status rules (including an empty body), isolation, NUL and oversized output, and syntax errors in a
body; `&&`/`||` precedence, statuses and syntax errors; quotes, escapes and
operators spanning lines, error line/column, the 65,536-byte command limit and
the `> ` continuation prompt on a pseudo-terminal. The QEMU self-test runs a
two-line command with a glob, a substitution, `&&` and `||`, and the console
test types a command across two lines at the prompt.

### Phase 2 increment: compound commands, functions, `cd` and here-documents (Stage 5 #5)

The flat Phase 1 command list became a tree: `slopsh/parse.c` keeps lists,
pipelines, simple commands and here-document reading, `slopsh/compound.c`
parses compound commands and function definitions, `slopsh/exec.c` runs
compound commands, `slopsh/functions.c` holds functions and `local` frames, and
`slopsh/builtins.c` the builtins. Each complete command is parsed into an arena
owned by a reference-counted source (`slopsh/arena.c`); a function definition
holds a reference, so function bodies, including multi-line bodies with
here-documents, are never re-parsed or copied. See
[D-028](DECISIONS.md#d-028--slopsh-compound-commands-functions-and-here-documents).

`make slopsh-test` has 61 host tests; the 17 new ones cover each construct with
success and error paths: `if`/`elif`/`else` statuses, `while`/`until`, nested
`break`/`continue` with counts and their errors, `for` with words, globs and
positional parameters, `case` with alternatives, brackets, quoting and literal
expansions, function arguments, `return`, recursion, redefinition while running,
redirected function bodies, special-builtin protection and the call-depth limit,
`local` with dynamic scope and export restoration, subshell isolation and groups,
`!`, `cd` with `HOME`, `-`, `PWD`/`OLDPWD` and errors, here-documents (expansion,
quoted delimiters, backslashes, `<<-`, several per line, descriptor numbers, in
functions and groups, a 60 KB body no command reads), here-document syntax
errors and the rejected body-after-`)` form, nesting limits and recursion
through 97 nested loops or ifs under a 1 MiB stack, and a function with a loop and a
here-document typed line by line at the `> ` prompt. The QEMU self-test runs a
multi-line function using `local`, `cd`, `for`, `case`, a subshell and a
here-document.

### Phase 2 increment: `true`, `false`, `test` and `[` (Stage 5 #12)

`slopsh/test.c` implements `test` and `[` from the POSIX `test` description,
dispatching on the argument count; `true` and `false` are two lines in
`slopsh/builtins.c`. sloplibc gained `access()` for `-r`, `-w` and `-x`. The
owner decided these are Slopsh builtins first, with a Slopbox version possible
later (D-029).

`make slopsh-test` has 67 host tests; the 6 new ones check `true`/`false` (also
with an empty environment, in loops and replaced by functions), every argument
count of `test` and `[` including operands that look like operators, string and
integer operators up to the 64-bit limits, every file operator on real files (a
FIFO, a socket, set-ID bits, links, nanosecond modification times, a mode 0 file
as non-root), `-t` on a pseudo-terminal, and each usage error with its exact
message and status 2. The QEMU self-test runs device, directory and permission
tests as root (`-r`/`-w` pass and `-x` fails on a mode 0 file). Benchmarks are
unchanged: the builtins add no work to startup or to scripts that do not use
them.

### Phase 2 increment: signals, traps and job control (Stage 5 #6)

`slopsh/signals.c` blocks the signals the shell handles and reads them from a
`signalfd` after each pipeline, at the prompt and in `wait`, and implements `trap`;
`slopsh/jobs.c` forks every child (`sh_fork`), puts jobs in process groups, hands
the terminal to the foreground job and back, keeps the job table and implements
`jobs`, `fg`, `bg` and `wait`. The parser accepts `&`, and `$!` expands. sloplibc
gained `sigaction` (SIG_DFL/SIG_IGN only), `getpgrp`, `tcgetpgrp`/`tcsetpgrp`,
`tcgetattr`/`tcsetattr` and `ENOTTY`. See
[D-030](DECISIONS.md#d-030--slopsh-signals-traps-and-job-control-without-signal-handlers).

`make slopsh-test` has 83 host tests; the 16 new ones cover background lists
(`&&`/`||`/`!` in them, in loops and groups, `$!`, `wait` statuses), `/dev/null`
input and ignored SIGINT/SIGQUIT for background jobs in scripts, `wait` and `jobs`
errors and job specs, traps between commands (in loops and functions, `$?` around
the action, an action resetting itself or calling `exit`), EXIT traps (with `exit`,
in subshells), ignoring and resetting, listing with quoting, signals ignored on
entry, `trap` errors, and `wait` interrupted by a trapped signal; after the PR
#28 review also `trap '' CHLD` and a SIGCHLD ignored on entry (statuses and `wait`
still work), a CHLD action that runs a command (runs once), a background job ending
while the CHLD action runs (the action runs again), the 1,024-job limit and
`jobs` with 70 operands, each failing before its fix. On a host
pseudo-terminal that is the shell's controlling terminal: Ctrl-C at the prompt and
at a continuation prompt, Ctrl-C ending a foreground command (the rest of the line
does not run) and a loop of builtins, an INT trap and `trap '' INT`; `&` and `jobs`,
Ctrl-Z, `bg`, a background job stopped by terminal input and `fg`, a pipeline as one
job, job specs and their errors; and terminal modes saved at Ctrl-Z, reapplied by
`fg` and restored when the job ends. The earlier prompt test still runs on a
terminal that is not the controlling one, and checks the "no job control" message.
Each new behaviour was also checked against a deliberately broken build (no mode
restore, no trap run): the matching tests failed.

`run-test-slopsh` now types into the QEMU console: Ctrl-C at the prompt (status
130, the line did not run), Ctrl-C ending `cat` while the shell keeps running, an
INT trap, `cat &` stopped by terminal input, `jobs` and `fg`, and Ctrl-Z with `fg`
(34 checks).

The 2026-12-04 benchmark (host, warm median of 60): 108,376 bytes of ELF, 0.117 ms
startup, 0.237 ms for one Slopbox command, 1.132 ms for the 1,000-line script,
7.725 ms for the 4.25 MB `cat | wc`, 152 KiB RSS. Each fork now changes the
signal mask twice more in the shell and once in the child; the results are within
the variation of earlier runs.

### Phase 2 increment: `"$@"`, `$*` and the POSIX table (Stage 5 #7)

`slopsh/word.c` expands `$@` and `$*` (and the braced special parameters): while
fields are produced, `$@` writes a field boundary after each parameter, and the
simple-command and `for` expansion turns a word into several arguments; elsewhere
both join with spaces. The section "POSIX conformance (XCU chapter 2)" above
lists the behaviours Slopsh follows, each with its test, and the deviations with
their reasons (acceptance criterion 4).

`make slopsh-test` has 88 host tests; the 5 new ones cover `"$@"` (empty and
spaced parameters, an empty first or only parameter (added after the PR #29 review,
failing before its fix), none at all, text around it, `''`/`""` next to it, braced
forms, `for`, functions, joins in assignments, `case`, here-documents and
redirections, no globbing of several fields), its errors and the argument limit,
reserved words when quoted, an interactive shell ignoring SIGTERM and SIGQUIT
(and running a TERM trap), and every deviation listed above.
`test_representative_posix_subset` compared Slopsh with the host's `/bin/sh`;
criterion 4 asks for written expectations, so it now has them. Benchmarks are
unchanged: the new code runs only when a word contains `$@` or `$*`.

### Stage 5 #13, PR 1: prefix assignments, `readonly`, `exec` and `command` (D-034)

The parser counts the leading `NAME=VALUE` words of a simple command
(`assignment_count`) instead of rejecting a command name after them.
`slopsh/eval.c` resolves the command first, then performs the assignments where
D-034 puts them: in the child for a program, in a saved frame (the code `local`
already used, now `sh_save_variable`/`sh_restore_variables`) for a function or
regular builtin, in the shell for a special builtin. `slopsh/variables.c` keeps
readonly names in their own list; `sh_setvar` and `sh_unsetvar` refuse them, and
prefix assignments are checked by name before anything runs. `exec` and
`command` are resolved in `eval.c`; `slopsh/command.c` implements `command
-v`/`-V`, and `sh_find_program` in `process.c` mirrors the `execve` search
without executing. Trap and readonly listings share one quoting routine.

`make slopsh-test` has 97 host tests; the 9 new ones cover prefix assignments
(programs, functions, regular and special builtins, no command name, expansion
order, prefix `PATH`, pipelines and background), their readonly errors, `readonly`
(listing read back by a script, marks ending with a `local`), every refusal on a
readonly name, `exec` with and without a command and its 126/127 and redirection
errors, `command` and `-v`/`-V`/`-p`, and on a pseudo-terminal a failed `exec` and a
readonly error that leave the interactive shell running with Ctrl-C still handled.
A failed `exec` at the prompt first left fd 2 on `/dev/null` (the redirections
were applied without a backup); the pseudo-terminal test failed before the fix.
Two deliberately broken builds (temporary assignments never restored; the signal
mask not restored after a failed `exec`) each failed the matching tests.

The 2026-12-04 benchmark (host, warm median of 60): 117,736 bytes of ELF (+9,360),
0.128 ms startup, 0.249 ms for one Slopbox command, 1.157 ms for the 1,000-line
script, 8.022 ms for the 4.25 MB `cat | wc`, 156 KiB RSS: within the variation
of earlier runs.

### Stage 5 #13, PR 2: `set --`, `shift`, `eval`, `.` and `times` (D-035)

The command reader moved from `main.c` to `slopsh/input.c` so `.` can run a file
through it while a command runs; `slopsh/script.c` holds `set`, `shift`, `eval`,
`.` and `times`. Positional parameters from `set` live in one block that the
function call owning it frees. sloplibc gained `times()` (`sys/times.h`), tested
with a child that burns two ticks of CPU time, a null buffer and EFAULT, on the
host and in QEMU.

`make slopsh-test` has 110 host tests; the 13 new ones cover `set` operands (in
and out of functions, values copied), the sorted listing read back by `.`, `set`
options still refused, `shift` and its errors, `eval` (joining and re-parsing,
functions, `break` and `exit` through it, here-documents, redirections) and its
syntax errors, `.` (PATH search, `return` also inside a function, nesting, empty
files) and its errors with file positions, `return` outside both, the `times`
format, `eval` and `.` recursion under a 1 MiB stack, and recovery from `eval` and
`.` syntax errors at an interactive prompt. Two deliberately broken builds (`.`
not ending `return`; `eval` without its depth check) each failed the matching
tests.

The 2026-12-04 benchmark (host, warm median of 60): 122,240 bytes of ELF (+4,504),
0.120 ms startup, 0.242 ms for one Slopbox command, 1.131 ms for the 1,000-line
script, 7.777 ms for the 4.25 MB `cat | wc`, 164 KiB RSS: within the variation of
earlier runs.

### Stage 5 #13, PR 3: shell options (D-036)

`slopsh/options.c` holds the option table, `set -o`/`+o` listings and `$-`; the
options are one process-wide bit set. `set -e` is checked per pipeline in
`eval.c` with a counter for where it is ignored (`exec.c` raises it for
conditions); `-x` is written by `assign()`; `-u`, `-f` and `$-` live in `word.c`;
`-C` and the new `>|` in `parse.c` and `redirect.c`; `-v`, `-n`, `ignoreeof` and
`-b` in the reader (`input.c`); `-m` and `pipefail` in `jobs.c`, whose job-control
start-up can now be switched off and on. `main.c` accepts the same options at
start-up.

`make slopsh-test` has 119 host tests; the 9 new ones cover each option with its
error paths (the `-e` exemptions and a dozen failing commands, `-u` in every kind
of word, `-x` format and `PS4`, `-C` with `>|` and `/dev/null`, `-a`, `pipefail`,
`-v` and `-n` scripts), the listings read back, `$-`, invocation options, a `#!`
option and their errors, and on a pseudo-terminal `$-` with `m` and `i`, `set
+m`/`-m`, `set -b` reporting a job that ends at the prompt, `ignoreeof`, `-n`,
`-u` and `-e`. Writing them found two bugs, fixed before commit: `set -oe NAME`
turned the option on before reporting the malformed group, and `set +o vi`
(produced by `set +o`) was refused. Two deliberately broken builds (conditions
not exempt from `-e`; `-C` ignored) each failed the matching tests.

The 2026-12-04 benchmark (host, warm median of 60): 126,840 bytes of ELF (+4,600),
0.127–0.150 ms startup over three runs, 0.233 ms for one Slopbox command,
1.127–1.182 ms for the 1,000-line script, 7.912 ms for the 4.25 MB `cat | wc`,
168 KiB RSS: within the variation of earlier runs.

### Stage 5 #13, PR 4: parameter operators and tilde expansion (D-037)

The word walker in `slopsh/word.c` gained modes (a brace word ending at `}`,
quoted contexts, assignments for tilde expansion) and shares its state with
`slopsh/param.c` (the operators) and `slopsh/tilde.c` through the private
`slopsh/expansion.h`. The same walker validates words at parse time, so an
operator's word with an open quote or a missing `}` asks for more input.

`make slopsh-test` has 126 host tests; the 7 new ones cover each operator with and
without `:` (on unset, empty and set variables, positional and special
parameters), that only the needed word is expanded, words with blanks, quotes,
`}` and newlines, assignment and error forms (readonly, positional, a script
ending, an interactive prompt continuing), lengths in bytes, the four pattern
removals with quoted and expanded pattern parts, `set -u`, syntax errors and
incomplete input, operators in here-documents and `case`, and tilde expansion
(start of words and brace words, assignments after `=` and `:`, quoting, `HOME`
unset or changed, an unknown user, `~NAME` from `/etc/passwd`). Two deliberately
broken builds (shortest and longest prefix removal swapped; tilde expansion
anywhere in a word) each failed the matching test.

The 2026-12-04 benchmark (host, warm median of 60, three runs): 131,424 bytes of
ELF (+4,584), 0.136–0.159 ms startup, 0.251–0.287 ms for one Slopbox command,
1.206–1.242 ms for the 1,000-line script (1.127–1.182 ms before this PR; the
assignment-heavy script now goes through the assignment expansion with its
tilde checks), 7.911 ms for the 4.25 MB `cat | wc`, 172 KiB RSS.

### Stage 5 #13, PR 5: arithmetic expansion (D-038)

`slopsh/arith.c` evaluates the expression by recursive descent with a precedence
table for the binary operators; `&&`, `||` and `?:` pass a "skip" flag to the side
they do not take. The word walker gained a mode that ends at the `)` matching the
opening parentheses, so the same code validates `$((...))` at parse time and
expands its text (as in double quotes) before evaluation. Overflow checks use the
compiler's `__builtin_*_overflow`, which the ELF audit confirms need no runtime
library.

`make slopsh-test` has 130 host tests; the 4 new ones cover every operator and
base, the 64-bit limits, variables (signed, blank-padded, empty, unset),
every assignment operator, expansion before evaluation (parameters, `$(...)`,
nested `$((...))`, quotes), short-circuiting without side effects, 26 error cases
(overflow of each operator, division and remainder by zero, shift ranges, invalid
numbers and variables, malformed expressions, `++`/`--`/`,`, a readonly variable,
201 nested parentheses), `set -u`, an interactive prompt continuing after an
error, and `$((...))` in loops, here-documents, `case` and operator words. The
whole suite also ran once against a Slopsh built with UBSan traps (1,585 trap
sites; not yet a build target, which is Stage 5 #10) with no trap. A deliberately
broken build (`&&`/`||` evaluating the skipped side) failed the matching test.

The 2026-12-04 benchmark (host, warm median of 60): 139,992 bytes of ELF
(+8,568), 0.137–0.152 ms startup, 0.275–0.295 ms for one Slopbox command, 8.1 ms
for the 4.25 MB `cat | wc`, 176–184 KiB RSS. Run back to back against the PR 3
build, the 1,000-line script takes 1.23–1.28 ms against 1.18–1.19 ms: about 5%
slower, from the extra per-character checks in the word walker (PR 4 and 5).

### Stage 5 #13, PR 6: `read`, `umask`, `getopts` and the criterion-10 script (D-039)

`slopsh/utilities.c` holds the three builtins. `read` reads byte by byte and, in an
interactive shell, waits through the prompt's own routine (`sh_await_input`, now
shared from `input.c`), so traps run and Ctrl-C cancels it. `tests/slopsh/posix.sl`
is installed as `/bin/slopsh-posix` in the slopinit images and checked by
`slopinit-selftest`; the host suite runs the same file. With this PR every feature
of Stage 5 #13 is implemented, the POSIX table lists each with its tests, and the
deviation list keeps only what lies outside #13.

`make slopsh-test` has 137 host tests; the 7 new ones cover `read` (splitting,
escapes, continuation, `-r`, `-d`, end of file, byte-by-byte input, NUL bytes,
redirections and `local`) and its errors (usage, names, readonly, a closed fd,
Ctrl-C at the prompt), `umask` (octal, symbolic `=`, `+`, `-` and copies, `-S`, the
mode of a new file) and its errors, `getopts` (grouped options, joined and separate
arguments, `--`, non-options, `OPTIND` reset, silent mode) and its errors, and the
criterion-10 script. `make run-tests` runs that script in QEMU in all five slopinit
images (PASS 2026-12-04). Deliberately broken builds and inputs (`read` ignoring
backslashes; `getopts` losing its place in `-ab`; one changed word in the
script) each failed the matching test, the last one in QEMU.

The 2026-12-04 benchmark (host, warm median of 60, two runs): 144,488 bytes of ELF
(+4,496), 0.119–0.127 ms startup, 0.249–0.256 ms for one Slopbox command,
1.260–1.265 ms for the 1,000-line script, 7.9–8.0 ms for the 4.25 MB `cat | wc`,
180 KiB RSS.

### Phase 5 increment: editing, history and completion (Stage 5 #8, D-040)

`slopsh/editor.c` edits a whole parser-bounded draft at the interactive prompt.
`slopsh/history.c` stores and merges private history snapshots, and
`slopsh/complete.c` completes literal command and path prefixes. The
[editing reference](#interactive-editing-and-history) lists the keys and limits.
The host suite exercises edits in older physical lines, Ctrl-C and status 130,
literal tabs, reverse search and cancellation, restoring drafts, history
permissions, unsafe files, simultaneous writes and eviction, terminal mode
restoration during traps and at exit, an oversized recalled line, command/path
completion and the dumb/nonterminal fallback. The QEMU serial test recalls and
runs a command with Up, alongside the existing multiline and job-control cases.

The 2026-12-04 host benchmark (warm median of 60): 162,072-byte ELF, 0.206 ms
startup, 0.416 ms for one Slopbox command, 2.417 ms for the 1,000-line script,
12.757 ms for the 4.25 MB `cat | wc` pipeline, and 204 KiB RSS.

### Completion hook for `spam` (Stage 8 #12 part 6, D-137)

`slopsh/complete-hook.c` runs `spam completion` for Tab on an argument of `spam`,
bounded in time (1 s) and output (64 KiB), with its output treated as hostile;
`slopsh/complete.c` now records the words of the simple command before the
cursor. The [editing reference](#interactive-editing-and-history) gives the rules.

The first version added five host tests: four with a fake `spam` that answers by
mode, and one with the real `spam` (`spam --vers` Tab runs `spam --version`).
The fake-`spam` tests cover:
- arguments passed and unescaped, and common prefixes;
- hostile output: a title escape, spaces, a 300-byte name, control bytes and a
  NUL;
- output without a final newline, and a failing helper;
- a helper that never ends and one that writes without end, each killed and
  reaped within the bound;
- where the hook does not run: in quotes, expansions and here-documents, after a
  redirection or an assignment prefix, for the command word itself, and when
  `spam` is a shell function.

The independent review (2026-12-12) led to these changes:
- **Own session.** The helper now leads its own session, because it could write
  to `/dev/tty`. This uses `setsid()`, which sloplibc already had.
- **One command per line.** The hook runs only when `spam` is the first command
  on the line.
- **Silent `fork` failure.** A failed `fork` is silent: `struct sh_launch` gained
  a `quiet` field, which only the hook sets.
- **Checked results.** The results of `close`, `kill` and the pause are checked.

Seven new tests (176 to 183 in the suite) cover:
- a helper that writes to `/dev/tty`;
- a helper that cannot leave the session, and a failed `fork`. Both use the
  fault-test shell's new `SLOPSH_TEST_SETSID_ERROR` and `SLOPSH_TEST_FORK_ERROR`
  switches;
- the 64 KiB limit at exactly 65,536 and 65,537 bytes;
- a child of the helper killed with it;
- the helper's descriptors;
- a `CHLD` trap that runs once.

The pipe case of the first test now expects no helper, and new cases cover
`;`, `&&`, `||`, `|`, `&`, `PATH=...;`, a function defined earlier on the line,
and a newline.

### UBSan build and generated lexer/parser inputs (Stage 5 #10, D-041)

`make slopsh-ubsan` builds and audits the UBSan trap shell and its matching
fault-injection binary. `make slopsh-test-ubsan` ran all 149 host tests against
them. `make slopsh-fuzz` fed the syntax-only stdin path 12,288 generated inputs
(12,122 distinct, seed `0x5a10`) in 5.08 seconds on 2026-12-04, including 1,024
known-valid and 1,024 known-incomplete grammar cases. No crashes, traps or
timeouts occurred. Both test targets are part of `make check`. See
[TESTING.md](../TESTING.md#running-tests) for the time limits and failure reports.

### Phase 5 increment: highlighting, suggestions and configuration (Stage 5 #9, D-042)

The interactive editor colours quotes, operators and comments and suggests
same-line suffixes from history. Its two display settings live in the
[editor and prompt configuration](#editor-and-prompt-configuration). Five new host tests cover
multiline colouring, explicit suggestion acceptance, both configuration
switches, invalid and untrusted files, and identical script output and exit
status with and without configuration. Both the regular and UBSan host
suites run these tests.

The 2026-12-04 host benchmark (warm median of 60): 166,432-byte ELF, 0.231 ms
startup, 0.472 ms for one Slopbox command, 2.507 ms for the 1,000-line script,
12.658 ms for the 4.25 MB `cat | wc` pipeline, and 200 KiB RSS.

### Prompt configuration (2026-12-06, D-101)

The prompt is configured in `~/.slopsh.conf` as described in
[editor and prompt configuration](#editor-and-prompt-configuration). The
2026-12-06 host suites pass 169 tests in the regular and UBSan builds. The new
cases cover the shipped root example, `{user}@{cwd} {mark}`, the right-hand
status and duration, `nonzero`/`always`/`never`, the one-second duration
threshold, `prompt_colors = auto` with and without `NO_COLOR`, invalid tokens and
values, a narrow terminal that hides the right prompt, a long UTF-8 directory
name, and a quoted `#`. The prompt is built without a process or heap allocation and is
rebuilt only between commands, so the non-interactive benchmark above is
unchanged.

### Default boot and serial acceptance (Stage 5 #11, D-043)

`make run` boots the interactive image. `make run-test-slopsh` launches the same
target and types the Stage 5 acceptance session: a redirected pipeline whose
output is read back from the file, a sorted glob, a multiline function with an
expanding here-document, history recall, job control, Ctrl-C and
`slopctl poweroff`. The test verifies a clean exit and checks the serial log
for kernel panic. All 49 console checks passed on 2026-12-04.

The closing benchmark (host warm median of 60): 166,432-byte ELF, 0.268 ms
startup, 0.449 ms for one Slopbox command, 2.327 ms for the 1,000-line script,
12.171 ms for the 4.25 MB `cat | wc` pipeline, and 204 KiB RSS.
