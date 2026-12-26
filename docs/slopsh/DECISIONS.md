# slopsh decisions

Decisions that apply only to slopsh. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-023 — slopsh Phase 1 uses freestanding C and the Unix process interface

- **Date:** 2026-12-03 · **Status:** implemented; merged to `main` in PR #19 (2026-12-03).
- **Problem:** Ship the first shell without adding a runtime dependency or
  locking later extensions into a second parser.
- **Options:** `no_std` Rust offers stronger memory ownership for spans and
  structured values, but here it needs a Rust target, panic and allocation
  strategy, libc FFI or a second syscall layer, and ELF audit integration.
  Freestanding C17 already uses Slopinux's startup, allocator, path and process
  APIs with static linkage, strict compiler diagnostics and no new build tools.
  Both options could use the same Linux terminal and process interfaces.
- **Choice:** C17 for the bounded Phase 1 shell. Parse each input line into a
  simple command-list AST before evaluation. Keep word validation and expansion
  on one quote scanner, and pass argv directly to a separate process layer.
  Isolate terminal detection from language evaluation. Use ordinary argv,
  environment, streams and statuses for slopbox interoperability.
- **Why:** Reuse the audited native toolchain and keep startup and process
  integration small. The syntax and execution layers can evolve independently
  as the language gains compound statements and structured values.
- **Consequences:** C requires explicit bounds and error checks. Phase 1 caps
  source lines, word count and expanded arguments; tests cover limits,
  representative scripts, malformed input, a PTY and real slopbox dispatch in a
  booted image. `# slopsh-version: 1` is an optional language marker, matched
  case-insensitively with optional blanks and colon to avoid running a versioned
  script under unintended semantics. Invalid `exit` operands stop a non-interactive
  script and leave an interactive session running. Structured
  pipeline conversion and any slopbox JSON schema are later phase work.

## D-024 — Text pipelines start concurrently with ordered redirections

- **Date:** 2026-12-03 · **Status:** implemented; merged to `main` in PR #20 (2026-12-03).
- **Problem:** Text pipelines need to stream without deadlock, preserve Unix
  descriptor ordering, and clean up even if a pipe or fork fails during setup.
- **Choice:** Keep a rolling pair of `O_CLOEXEC` data pipes and launch all
  stages before waiting. A private start pipe holds each child until setup
  succeeds. The parent releases one byte per stage atomically, or closes the
  pipe on failure so children exit without running a partial pipeline. No
  process-wide cleanup signals are needed. The last stage's status is reported.
- **Descriptors:** Connect the pipe first, then apply redirections in parse
  order. Isolate pipeline builtins in child processes. For a stand-alone
  builtin, save each changed descriptor and its close-on-exec flag and restore
  them after use. Shell syntax exposes descriptors 0–9; the script source and
  backups use private descriptors above that range via `F_DUPFD_CLOEXEC`.
  Output redirections create files with mode `0666` filtered through `umask`,
  matching conventional shells.
- **Errors:** Failure setting up a special builtin's redirections (`exit`,
  `export`, `unset`, `:`) stops a non-interactive shell with status 1. An
  interactive shell reports it and continues. Descriptor restoration exits only
  if a standard descriptor or its original flags cannot be restored; diagnostics
  use the saved stderr when available. Backup-close errors and nonstandard
  descriptor restoration errors are reported as status 1 without forcing exit.
- **Consequences:** Parent pipe descriptor use is bounded, independent of
  stage count. Setup needs two extra descriptors for the start pipe.
  A setup failure produces status 1; redirection failure during a running
  pipeline affects that stage. Process groups, terminal handoff and `pipefail`
  are out of scope for this increment.

## D-026 — Stage 5 covers slopsh Phases 1, 2 and 5; Phases 3, 4 and 6 move to Stage 10

- **Date:** 2026-12-03 · **Status:** accepted by the owner.
- **Problem:** The ROADMAP rule requires measurable acceptance criteria before a stage can
  be called complete, and Stage 5 had none. Its six slopsh phases span a full Unix shell,
  a typed scripting language, structured pipelines and slopbox structured output; holding
  Stages 6–9 until all six are done delays login, packages and networking for features
  none of them needs.
- **Options:** (a) all six phases close Stage 5; (b) Phases 1–2 only; (c) Phases 1, 2
  and 5: a complete Unix shell with interactive editing.
- **Choice:** (c), chosen by the owner. Phases 3, 4 and 6 form Stage 10, keeping their
  phase numbers; its criteria are written before it starts. The owner also decided that
  `make run` boots to a slopsh prompt at the end of Stage 5 (VISION.md success criterion
  1), and that correctness is measured against docs/slopsh/README.md plus a tested list of POSIX
  shell behaviours with documented deviations, not full POSIX conformance.
- **Consequences:** The Stage 5 criteria and work items are in ROADMAP.md. A system
  built through Stage 9 has a Unix-style shell with no typed values or `|>`; `slopbox
  ps --json` and the other structured-output work wait for Stage 10 unless the owner
  moves it forward.

## D-027 — slopsh command substitution, globbing and multiline input

- **Date:** 2026-12-03 · **Status:** implemented (Stage 5 #4).
- **Problem:** Phase 2 needs `$(...)`, pathname expansion, `&&`/`||` and commands
  spanning lines, without giving up slopsh's rule that expanded text is never
  re-parsed or split (D-023), and with bounded memory.
- **Choices:**
  - **Input:** read physical lines until the parser stops reporting an
    *incomplete* error (open quote, trailing `\`, `|`, `&&`, `||`, open `$(`),
    then parse and run the whole command. Per-line 16 KiB and per-command 64 KiB
    limits; the AST limits stay as in Phase 1. A syntax error discards the whole
    command. Errors point at the opening quote or `$(` when the input ends.
  - **`$(...)`:** the body is validated by parsing it as a nested list (no
    parenthesis counting), at most 16 levels deep; each validation borrows a
    heap AST. At expansion time the body runs in a fork with stdout on a pipe,
    and the parent reads the output into the command's argument space. Trailing
    newlines are removed. Output with a NUL byte or over the argument space fails
    the command (status 1). Rejecting NUL is chosen over silently dropping it.
    The output is never split or globbed. An empty substitution is still one
    (empty) argument, consistent with "one lexical word, one argument". Backquotes
    are rejected: their escaping rules are error-prone and `$(...)` covers them.
    `$((` is rejected until arithmetic is designed.
  - **Globbing:** only the unquoted `*`, `?`, `[` written in the script are
    pattern characters; expansion results and quoted text are escaped in a
    parallel pattern buffer. This keeps the no-re-parsing rule while giving the
    usual `*.c` behaviour. A pattern matching nothing stays literal (POSIX), not
    an error, so POSIX-style scripts keep working. `.` and `..` are never results,
    even for `.*`, so `rm -r .*` cannot reach the parent directory. Matching is
    byte-wise (no locale). Results are sorted by full path in byte order (insertion
    sort; at most 4,096 arguments per command). The directory walk loops over
    literal components and recurses only for wildcard ones, with no per-call
    buffers, so deep patterns do not exhaust the stack. Assignment values and redirection
    operands are not globbed, which POSIX permits and avoids ambiguous redirects.
  - **`&&`/`||`:** a connector on each pipeline in the flat AST; equal precedence,
    left to right.
- **Consequences:** `$(...)` costs a fork per substitution. Scripts relying on
  field splitting of `$(cmd)` (`for f in $(ls)`) must be written differently once
  loops exist; that deviation goes into the POSIX table (Stage 5 #7).

## D-028 — slopsh compound commands, functions and here-documents

- **Date:** 2026-12-03 · **Status:** implemented (Stage 5 #5).
- **Problem:** Compound commands nest lists inside commands, which the flat
  Phase 1 arrays cannot represent; functions must outlive the input line that
  defined them; here-document bodies come after the command that uses them.
- **Choices:**
  - **Syntax tree in an arena, owned by a reference-counted source.** Each
    complete command is copied into a `sh_source` and parsed into that source's
    arena. Nodes point into the text, as before. Defining a function takes a
    reference to its source, and each running call takes another, so a body
    stays valid if the function is redefined (even by itself) while it runs. No
    function body is copied or re-parsed. Options rejected: copying the
    definition's text and re-parsing it (breaks bodies whose here-document lines
    follow the closing brace, and parses twice); deep-copying the tree.
  - **Grammar:** reserved words are recognised only unquoted, as whole words, in
    command position; every list stops at `)`, `;;`, NUL or a closing reserved
    word, and the caller checks that it is the one expected. Missing closing
    words at the end of input are *incomplete*, so the multiline reader of D-027
    keeps reading. Limits: 100 nested compound commands in the text, 256
    pipeline stages, 256 nested function calls.
  - **Stack budget (corrected after the PR #25 review).** The first version
    claimed these limits fit a 1 MiB stack; they did not: recursion through
    nested bodies multiplies them (97 nested loops × recursion crashed an 8 MiB
    stack). Now one run-time budget, 1,000 levels, counts compound commands and
    function calls being executed together. Large scratch arrays (parser word and
    redirection lists, `for`/`case` words, the variable-name buffer of `$NAME`,
    pipeline stage arrays) were moved to the heap or out of the recursive path,
    leaving about 400 bytes per level, so the budget uses under half of a 1 MiB
    stack. Reaching a depth limit prints an error and abandons the whole
    top-level command (status 1), including enclosing loops, which would
    otherwise keep running; the next top-level command runs normally. Tests
    recurse through 97 nested loops and ifs under a 1 MiB stack.
  - **Here-documents:** a `<<` operand queues the redirection; the next newline
    token reads the bodies in order. Bodies with an unquoted delimiter are
    validated when read (backquotes, unterminated `$(`), expanded each time the
    redirection is applied, and written to an anonymous `memfd_create` file
    before being placed on the descriptor. A pipe would need a writer process
    (and reaping it) for bodies larger than the pipe buffer; a temporary file
    needs a writable directory. `memfd_create` needs Linux 3.17 with
    `CONFIG_MEMFD_CREATE`, which a project-built kernel must keep (D-010).
    A here-document started inside `$(...)` must have its body inside it too;
    POSIX lets the body follow the enclosing command, but slopsh rejects that
    form (a syntax error) instead of handing the pending body to the outer
    parser. It goes into the POSIX deviation table (Stage 5 #7).
  - **Functions and builtins:** lookup order special builtins (`:`, `break`,
    `continue`, `exit`, `export`, `return`, `unset`), functions, regular
    builtins (`cd`, `local`), `PATH` (POSIX 2.9.1). Special builtins cannot be
    redefined. `local` is dynamic scoping with saved and restored value and
    export state per call frame. `break`/`continue`/`return` set flags on the
    shell state that every list checks; function calls, subshells and pipeline
    stages start with no enclosing loop.
  - **`cd` is physical:** `PWD` is `getcwd()` after `chdir`; there is no logical
    `-L` mode and no `CDPATH`. This avoids tracking `..` through symbolic links;
    it is listed for the POSIX deviation table (Stage 5 #7).
  - **`case` patterns follow D-027:** expansion results in a pattern are literal,
    unlike POSIX; also for the deviation table.
- **Consequences:** Expanded words for `for` and function arguments are copied
  out of the shared argument buffer before the body runs. GCC `-fanalyzer`
  cannot follow a `local` save record into the caller's frame list; `save_variable`
  carries a local `-Wanalyzer-malloc-leak` exemption (STATUS.md). slopbox has no
  `true`, `false` or `test`, so conditions use other commands until those exist
  (resolved by D-029: slopsh builtins).

## D-029 — `true`, `false` and `test`/`[` are slopsh builtins first

- **Date:** 2026-12-04 · **Status:** decided by the owner (with the second developer);
  implemented (Stage 5 #12).
- **Problem:** Shell conditions (`if`, `while`, `&&`) need `true`, `false` and
  `test`/`[`. Neither slopsh nor slopbox provides them (D-028 consequences).
- **Options:** slopbox commands only; slopsh builtins only; both.
- **Choice:** slopsh provides them as regular builtins now. They may also be added to
  slopbox later if something outside the shell needs them as programs (for example a
  unit's `exec` line or a program calling `execve`). The idea of having the same
  command both in the shell and in the multi-call binary follows the owner's
  reference to BusyBox's design; no code is taken from BusyBox (AGENTS.md §3).
- **Why:** Conditions are evaluated constantly in scripts, so a builtin avoids a
  fork and exec for each one, and slopsh scripts keep working when slopbox is
  absent. Nothing outside the shell needs them yet.
- **Consequences:** `test`/`[` follows the POSIX `test` utility specification
  (XCU, argument-count rules); the supported operators and any deviations go into
  docs/slopsh/README.md and the POSIX table of Stage 5 #7. Deviations so far: more than four
  arguments (`-a`, `-o`, nested parentheses; obsolescent in POSIX) is a usage error;
  a regular builtin is used without first searching `PATH`; and `-r`/`-w`/`-x` check
  the real user and group IDs with `access(2)` (added to sloplibc for this), where
  POSIX asks for the effective IDs. The results differ only in a set-ID program, and
  Slopinux has none yet; `faccessat2(AT_EACCESS)` would switch to the effective IDs.
  Integers with leading or trailing blanks are a usage error (POSIX does not require
  accepting them, though many shells do). If a slopbox version is added later,
  both implementations must give the same results, checked by shared test cases.

## D-030 — slopsh signals, traps and job control without signal handlers

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #6); the disposition-only
  `sigaction` restriction is superseded in part by D-165.
- **Problem:** `trap`, Ctrl-C at the prompt and job control (`&`, `jobs`, `fg`,
  `bg`, Ctrl-Z) need the shell to react to signals, and sloplibc deliberately has no
  asynchronous signal handlers (D-019: components block signals and read them from a
  `signalfd`). Job control also needs terminal process groups and terminal modes,
  which sloplibc did not have.
- **Choices:**
  - **No handlers: a signalfd read at safe points.** slopsh blocks every signal it
    handles and reads them from a `signalfd` after each pipeline, while waiting at the
    prompt (`poll` on stdin and the descriptor) and inside `wait`. This is exactly when
    POSIX says traps run: a signal that arrives while a foreground command runs is
    acted on after it completes, and `wait` returns 128 + the signal, after which the
    trap runs. Rejected: handlers that set a flag (need a `sigaction` with a restorer
    trampoline and `EINTR` handling at every blocking call; against D-019).
    Blocked: SIGCHLD whenever the descriptor exists (so `wait` cannot miss an exit:
    it creates the descriptor before its first check); each trapped signal; in an
    interactive shell also SIGINT, SIGQUIT, SIGTERM, SIGTSTP, SIGTTIN and SIGTTOU,
    which it ignores unless trapped (POSIX), SIGINT cancelling the input or the
    running command. A script creates the descriptor only when `trap` or `wait`
    needs it, so a script without them costs no extra descriptor or system call.
  - **Children.** `sh_fork` blocks all signals around `fork`; the child drops the trap
    actions (ignored signals stay ignored), restores the signal mask slopsh started
    with, and only then can receive anything. So a background job of a script
    already ignores SIGINT/SIGQUIT (POSIX: asynchronous lists without job control)
    before any signal reaches it, and stdin is `/dev/null` before its redirections.
    `execve` always gets the startup mask. A subshell or background list runs an
    EXIT trap it set itself.
  - **SIGCHLD keeps its default disposition** (corrected after the PR #28 review).
    With `SIG_IGN` the kernel reaps children itself and `waitpid` fails, so the shell
    could report no status and `wait` hung. `trap '' CHLD` is only recorded, and a
    SIGCHLD ignored when slopsh starts is reset to the default (unlike the POSIX rule
    for other signals ignored on entry; for the deviation table). SIGCHLD that arrives
    while the CHLD action runs is discarded: the action's own commands would
    otherwise queue it again forever. Each child of the shell outside the action
    still runs the action once (an external `printf` in a script is such a child).
    Since the action's foreground commands are reaped before it returns, the shell
    checks its job table before and after the action: if a background job ended or
    stopped meanwhile, the action runs once more instead of losing that SIGCHLD.
  - **`trap '' SIG` uses `SIG_IGN`**, so started commands inherit it, as POSIX
    requires. This needs a real disposition change, so sloplibc gained `sigaction`,
    **limited to `SIG_DFL` and `SIG_IGN`**: a function handler or `sa_flags` is
    refused with `EINVAL`, keeping D-019's rule while still letting programs ignore
    or restore signals. Signals ignored when a non-interactive shell starts cannot
    be trapped or reset (POSIX; silently left alone).
  - **Job control** is on when the shell is interactive and its process group owns
    the terminal (otherwise it says "no job control" and runs without it). The shell
    keeps a duplicate of the terminal above fd 9, leads its own process group, and
    gives each job (a pipeline's stages share one group) its own group; the parent
    and child both call `setpgid` and, for a foreground job, `tcsetpgrp` (the child
    has SIGTTOU blocked at that point). The foreground job is waited for with
    `waitpid(-pgid, WUNTRACED)`; when it stops, the shell takes the terminal back,
    saves the job's terminal modes and restores its own (`tcgetattr`/`tcsetattr`,
    added to sloplibc with `tcgetpgrp`/`tcsetpgrp`/`getpgrp`); `fg` reapplies the
    job's modes. A foreground job killed by SIGINT abandons the rest of the
    top-level command, as Ctrl-C in the shell itself does.
  - **Jobs** are tracked per process (running, stopped, done), and slopsh only ever
    waits for pids it started, never `waitpid(-1)`, so it cannot reap a pipeline
    stage or command substitution that another part of the shell waits for.
    `LIST &` runs the and-or list in a forked shell (a lone simple command is
    executed by that child directly, so `$!` is the command); the job table is
    bounded to 1,024 entries by forgetting the oldest finished jobs. The job's
    record is allocated before the fork, so when 1,024 jobs are unfinished (or memory
    runs out) `&` fails with status 1 and starts nothing, rather than leaving a
    process the shell could never wait for (PR #28 review). Command
    substitutions are not jobs and stay in the shell's process group.
  - **Formats** follow POSIX `jobs`: `[N] C STATE COMMAND` with `+`/`-`/space for
    the current/previous job and states `Running`, `Stopped (SIGTSTP)` (the stopping
    signal), `Done`, `Done(N)` and `Terminated (SIGNAME)`; `&` in an interactive
    shell prints `[N] PID`; finished jobs are reported before the next prompt.
- **Consequences / deviations** (for the POSIX table, Stage 5 #7): no `kill`
  builtin, so `kill %1` is not available (slopbox `kill` takes pids; `kill -- -PGID`
  is not supported either); `jobs` in a subshell or pipeline lists nothing (the
  table is not inherited); `trap -p` and trap listing inside `$(...)` are not
  supported; no SIGHUP is sent to jobs when the shell exits (the kernel sends
  SIGHUP and SIGCONT to stopped jobs whose group becomes orphaned); `wait` does
  not return for a stopped job. Typing Ctrl-C in the moment between starting a
  command and handing it the terminal reaches the shell instead (it then abandons
  the rest of the line once the command ends); every shell has this window. An
  interactive shell ignores SIGTERM, so the `shell` unit sets `stop_timeout = 1`
  (D-025 update).

## D-031 — `"$@"` and `$*` without field splitting

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #7).
- **Problem:** `"$@"` (pass every positional parameter on as its own argument) is
  the usual way to write wrappers, and it was a syntax error. slopsh has no field
  splitting (D-027), where POSIX defines `$@` and `$*` partly through it.
- **Options:** list it as a deviation (leaves the most common wrapper idiom
  unusable); add field splitting (reverses D-027); expand `$@` into separate fields
  directly, without splitting anything else (chosen).
- **Choice:**
  - Where arguments are produced (simple commands, `for` words), `$@` ends the
    current field after each parameter; text before and after joins the first and
    last fields. Unquoted `$*` behaves the same, since without splitting the only
    difference POSIX makes is the split. `"$*"` is one field joined with spaces
    (slopsh has no `IFS`).
  - A word made only of `$@` (quoted or not) gives no field when there are no
    parameters; any other part, including `''` or `""`, keeps one field. An empty
    parameter is an empty field, unquoted too, since slopsh never deletes empty
    fields (D-027); POSIX deletes it from unquoted `$@`.
  - Where a single string is needed (assignments, redirection targets, `case`
    words, here-documents) both join with spaces.
  - A word that `$@` turns into several fields is not globbed: the fields are
    data (D-027), and globbing each piece would let the pattern characters
    written next to `$@` apply to only some of them.
- **Consequences:** the expansion keeps one contiguous buffer with `'\0'` field
  boundaries, so no extra allocation. The POSIX table in docs/slopsh/README.md lists the
  remaining deviations with their reasons (acceptance criterion 4).

## D-033 — Stage 5 #13 is delivered in six PRs; `set` supports every POSIX option

- **Date:** 2026-12-04 · **Status:** decided by the owner.
- **Problem:** D-032 asked for an agreed split of work item #13 before it starts, and
  the scope of `set` (criterion 10 needs only `set --`) was open.
- **Options for `set`:** only `--` and listing; `--`, listing and `-e -u -x -f`; every
  POSIX option.
- **Choice (owner):** every POSIX `set` option (`-a -b -C -e -f -h -m -n -u -v -x` and
  their `-o` names, `+` forms, `set -o`/`set +o` listing, and `$-`). The work is
  split into PRs, each with docs, success and error-path tests and a STATUS update,
  in this order:
  1. prefix assignments (`x=1 cmd`), `readonly`, `exec`, `command` — first, because
     `readonly` changes every path that sets a variable;
  2. `set --` and variable listing, `shift`, `eval`, `.`, `times` (with a sloplibc
     `times` wrapper);
  3. the `set` options and `$-`;
  4. `${...}` operators and tilde expansion;
  5. arithmetic `$((...))`;
  6. `read`, `umask`, `getopts`, the QEMU self-test script of criterion 10, and the
     final move of every #13 row from the deviation list into the POSIX table.
- **Consequences:** until PR 3 lands, `set` with an option is a usage error (status 2),
  documented as unfinished in docs/slopsh/README.md and STATUS.md. Technical choices inside each
  PR (such as how `read` splits fields without `IFS`, D-027) get their own entries.

## D-034 — Prefix assignments, `readonly`, `exec` and `command` in slopsh

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 1 of D-033).
- **Problem:** XCU 2.9.1 leaves open whether prefix assignments to a function
  persist or are exported, and how they combine with `local`; `readonly` needs a
  place in a variable model that keeps shell variables in a list and exported
  ones only in `environ`; `exec` and `command` change descriptors and the lookup
  order that the evaluator owns.
- **Choices:**
  - *Prefix assignments* are expanded after the redirections (XCU order). For a
    program they are set in the forked child just before `execve`, so the shell
    never changes; for a function or regular builtin they are saved in a frame
    like `local`'s, set exported, and restored afterwards (as bash does); for a
    special builtin they stay in the shell. Reusing the `local` save/restore code
    keeps one mechanism for every temporary variable.
  - *`readonly`* is a separate list of names, so a name can be readonly while
    unset. `sh_setvar`/`sh_unsetvar` refuse readonly names; only restoring a saved
    frame bypasses the check and drops the mark (the readonly variable was the
    temporary one). Prefix assignments are checked by their literal names before
    anything runs, so a readonly error never starts a program or forks.
  - *Assigning a readonly variable* ends a non-interactive shell (XCU 2.8.1); other
    builtin failures on readonly names keep the existing Phase 1 deviation (status
    1 or 2, script continues). Ending the script protects whatever relied on the
    value; a builtin's failure is visible in `$?`.
  - *`exec` with a command* runs through the same temporary path as a regular
    builtin: redirections saved and assignments framed. On success the backups
    (close-on-exec) vanish with the shell; on failure an interactive shell gets its
    descriptors, variables and signal mask back. `exec` without a command applies
    redirections without saving them.
  - *`command`* is resolved in the evaluator, not as a builtin body, because it
    re-enters the lookup (skipping functions, demoting special builtins) and must
    still honour prefix assignments and redirections. `-v`/`-V` share a
    `sh_find_program` that mirrors the `execve` search without executing.
- **Consequences:** `export NAME` of an unset readonly name is an error (no
  exported-but-unset variables). The `set` options of D-033 PR 3 will add `-a`
  (allexport) on top of `sh_setvar`.

## D-035 — `set` operands, `shift`, `eval`, `.` and `times` in slopsh

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 2 of D-033).
- **Problem:** `set --` needs storage for positional parameters that outlives the
  argument buffer; `.` must read a file command by command like a script while a
  command is running; XCU leaves some error handling to the shell.
- **Choices:**
  - *Positional parameters set by `set`* are one allocation (pointers and text)
    owned by `positional_block`. A function call saves the caller's block and frees
    its own on return, so `set` inside a function never leaks or changes the
    caller's parameters. `shift` only moves the pointer.
  - *`.` reuses the script reader* (moved from `main.c` to `input.c`): the static
    line and command buffers are safe to share, because each complete command is
    copied into its own source before it runs. Only the top-level reader prompts or
    handles Ctrl-C. Nesting is limited to 64 files (each holds a descriptor) and by
    the existing 1,000-level execution depth.
  - *A syntax error in `eval` or a `.` file* ends a non-interactive shell with
    status 2, as at top level and as XCU 2.8.1 requires; an interactive shell
    reports it and returns 2. Lookup and usage errors (`.` file not found, `shift`
    past the end) keep the Phase 1 deviation: status 1 or 2 and the script goes on.
  - *`.` searches `PATH` only* for a name without `/` (no fallback to the current
    directory, as XCU specifies), for a readable regular file, and takes exactly one
    operand: `. FILE ARG...` is not POSIX and is a usage error. `return` ends the
    file, also from inside a function's caller chain only at the file's own level.
  - *`times`* uses sloplibc's new `times()` and prints POSIX's `%dm%fs` format with
    integer arithmetic: Linux x86_64 counts 100 ticks a second (`USER_HZ`, a fixed
    kernel ABI), so the six decimals are exact.
  - *`set` options* are a usage error naming the option until D-033 PR 3.
- **Consequences:** `set` lists variables sorted by byte value (C locale) and
  leaves out inherited names that are not valid shell names, so the listing can
  always be read back.

## D-036 — slopsh shell options (`set -e`, `-u`, `-x`, … and `-o` names)

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 3 of D-033).
- **Problem:** the owner asked for every POSIX `set` option (D-033). Several touch
  the whole shell (`-e`, `-u`, `-x`), some depend on features slopsh does not have
  yet (`vi` needs the line editor of Stage 5 #8, `nolog` needs history, `-h` a
  command-location memory), and the XCU rules for `-e` are subtle.
- **Choices:**
  - *Storage:* one process-wide bit set (`sh_options`); forks copy it, which is the
    subshell inheritance XCU requires. Job control keeps its own state and mirrors
    `monitor` into the set.
  - *`-e`:* checked once per pipeline, where it ran. A counter marks where -e is
    ignored (conditions of `if`/`while`/`until`, `!` pipelines, and-or members
    before the last) and is inherited by everything run there, function bodies
    included. A compound command other than a subshell never triggers on its own
    status, because the commands inside it were already checked; a function call
    is a simple command and does.
  - *`-u`:* an unset variable, positional parameter or `$!` is an expansion error
    that ends a non-interactive shell (XCU 2.8.1). Words that slopsh expands in a
    program's own process (its redirections, here-documents and prefix
    assignments) fail only that command; moving those expansions into the shell
    would change the D-034 order for a rare case. With `-e` the failure still ends
    the script.
  - *`-x`:* the trace is written when the prefix assignments are expanded, the one
    point every simple command passes after expansion; words are quoted with the
    `set` listing's rules. `PS4` is used without expansion: parameter expansion of
    arbitrary text is not available outside a word.
  - *`-C`:* `>` creates new files with `O_EXCL` and accepts an existing file only
    if it is not regular (`/dev/null`); `>|` was added to override it.
  - *`-b`:* a job's end is reported while the shell waits at the prompt (on
    SIGCHLD), then the prompt is shown again; while a command runs, reports wait
    for the next prompt as before.
  - *`ignoreeof`:* ten consecutive end-of-files still leave, so a terminal that has
    gone away cannot make the shell spin.
  - *Deferred or without effect:* `set -o vi` is refused until Stage 5 #8 (turning
    it off is accepted); `nolog` and `-h` are accepted and have no effect, because
    there is no history and no remembered command locations; PATH is searched on
    every call.
  - *Invocation:* `slopsh` takes the same letters and `-o` names before `-c` or the
    script, so `#!/bin/slopsh -e` works; `-i` and `-s` are not supported.
- **Consequences:** `pipefail` (POSIX.1-2024) is included. Each deferred piece is
  listed in docs/slopsh/README.md's deviations.

## D-037 — `${...}` parameter operators and tilde expansion in slopsh

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 4 of D-033).
- **Problem:** XCU 2.6.2 operators and 2.6.1 tilde expansion must fit slopsh's
  existing rules: no field splitting and expansion results that are never
  patterns (D-027), bytes as characters (D-014), and one scanner that both
  validates and expands a word.
- **Choices:**
  - *One scanner:* the word walker gained modes: a brace word ends at an unquoted
    `}` and may hold blanks and newlines; inside double quotes (or a
    here-document) the word of `-`, `=`, `?` and `+` is quoted too and `'` is an
    ordinary character, while a `%`/`#` pattern keeps its own quoting, as XCU
    specifies. Only the word that is needed is expanded. The operator code lives
    in `param.c`, tilde expansion in `tilde.c`, sharing a private header.
  - *Patterns:* `%`, `%%`, `#`, `##` use the glob matcher on bytes. As everywhere
    in slopsh, pattern characters act only where written in the script: `${f#$p}`
    takes `$p` literally (POSIX would treat its `*` as a pattern). The search is
    quadratic in the value's length in the worst case; values are bounded by the
    131,072-byte argument space.
  - *Errors:* `${x?msg}` and `${1=x}` (only variables can be assigned) are
    expansion errors that end a non-interactive shell; assigning a readonly
    variable through `${x=...}` is reported as such. `set -u` does not apply to
    `-`, `=`, `?`, `+` and does to `#`, `%` and `${#x}`. `${#@}` and `${#*}` give
    `$#`.
  - *Tilde expansion* happens at the start of a word, of a brace word, and in real
    assignments (prefix and assignment-only, not `export NAME=~`) after `=` and
    each unquoted `:`. `~` is `HOME`; `~NAME` is read from `/etc/passwd` (at most
    1 MiB, no NSS, as Slopinux has no other account database yet). An unset HOME
    or unknown user leaves the word as written; a quoted `~` or prefix is never
    expanded. The result is literal.
  - Inside double quotes, `"${x:-~/a}"` is not tilde-expanded (the word is
    quoted), as in dash.

## D-038 — Arithmetic expansion `$((...))` in slopsh

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 5 of D-033).
- **Problem:** XCU 2.6.4 leaves the integer width, overflow, `++`/`--` and the
  `$((` versus `$( (` ambiguity to the shell, and C's own rules make overflow and
  some shifts undefined behaviour, which slopsh must never execute.
- **Choices:**
  - *Signed 64-bit (`long`)*, the C type XCU names. Constants are decimal, octal
    (leading `0`) and hexadecimal (`0x`); a constant that does not fit is an error.
  - *Errors instead of wrapping:* overflow of `+ - * / << unary-`, division or
    remainder by zero and shift counts outside 0..63 are expansion errors (a
    script ends with status 1; an interactive command fails). Silent wrap-around
    hides bugs, and C leaves it undefined. `LONG_MIN % -1` is defined as 0; `>>`
    keeps the sign. The checks use the compiler's overflow built-ins, which need
    no runtime library (the ELF audit passes).
  - *Operators:* everything XCU lists, by C precedence, with `&&`, `||` and `?:`
    short-circuiting (the branch not taken is parsed but neither evaluated nor
    allowed to fail). `++`, `--` (optional in XCU) and the comma operator are
    errors, so `x--1` cannot mean two different things.
  - *Variables* named without `$` must hold an integer constant with an optional
    sign and blanks around it; unset or empty is 0, or an error under `set -u`.
    Assignments go through `sh_setvar` (readonly, `set -a`).
  - *Expansion first:* the text up to the matching `))` (parentheses counted) is
    expanded as in double quotes, then evaluated. `$((` always starts arithmetic;
    a command substitution that starts with a subshell needs a space: `$( (cmd) )`.
  - Nesting is limited to 200 levels of parentheses and operators, so a hostile
    expression cannot exhaust the stack.

## D-039 — `read`, `umask` and `getopts` in slopsh; Stage 5 #13 closes

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 6 of D-033;
  the `read` splitting rule was approved by the owner on 2026-12-04).
- **Problem:** these utilities change the shell itself, so they must be builtins.
  `read` normally splits with `IFS`, which slopsh does not have (D-027).
- **Choices:**
  - *`read [-r] [-d DELIM] NAME...`* splits at unprotected spaces, tabs and
    newlines; each NAME but the last gets one field and the last gets the rest of
    the line without trailing blanks (owner's choice). It reads one byte at a time
    so a later command still sees the rest of its input, accepts lines up to 1 MiB,
    drops NUL bytes, and in an interactive shell waits like the prompt, so Ctrl-C
    cancels it (status 130). Status 1 at end of file, 2 on an error. `-d` is from
    POSIX.1-2024; `-p` and the other bash options are not provided.
  - *`umask [-S] [MASK]`* accepts octal masks up to 0777 and chmod-style symbolic
    modes applied to the complement of the mask (`u=rwx,g=rx,o=`, `g+w`, `o=u`;
    `s` and `t` have no mask bits); `-S` prints the symbolic form.
  - *`getopts`* keeps its position inside grouped options (`-abc`) in shell
    state tied to the OPTIND value it last set; setting OPTIND (to 1 or any other
    value) starts over at that word. The shell sets `OPTIND=1` at start-up (XCU), so
    `set` lists it.
  - *Criterion 10:* `tests/slopsh/posix.sl` is installed as `/bin/slopsh-posix` in
    the slopinit images; slopinit's self-test runs it through its `#!/bin/slopsh -eu`
    line and compares one output line that covers `set --`, `shift`, `eval`, a
    prefix assignment, `${x:-default}`, `$((...))` and the other #13 features. The
    host suite runs the same script and expects the same line.
- **Consequences:** every feature of Stage 5 #13 is implemented. What XCU lists and
  slopsh still lacks (backquotes, `<>`, descriptors above 9, `alias`, `kill`,
  `type`, `pwd`, `echo` as builtins, `PPID`, `LINENO`, `IFS`, `PS1`, `PS2`, `ENV`,
  `-i`, `-s`) stays outside #13; the owner can add any of it later.

## D-040 — slopsh prompt editor and history

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #8).
- **Problem:** Edit a command across physical lines, recall and search history,
  and complete names without an external runtime library or changes to scripts.
- **Choices:**
  - Enable noncanonical, no-echo input only while editing on a foreground
    controlling terminal with an ANSI-capable `TERM`. Keep kernel-generated
    signals and the existing `signalfd` wait. Restore the saved terminal modes
    before the evaluator, traps or foreground commands use the terminal.
  - Keep the whole draft under the existing parser limits. The parser decides
    when Enter needs a continuation; changing an earlier line does not require
    a second grammar or a separate multiline parser. Render a single scrollable
    row to avoid terminal wrapping and scrollback dependencies, with byte escapes
    for text that could otherwise control the terminal.
  - Complete literal words by scanning directories and reusing the word lexer
    for preceding tokens. Never expand or evaluate the draft during completion.
    Quote inserted syntax bytes and extend ambiguous matches only to the common
    prefix.
  - Use a bounded NUL-delimited history snapshot (100 entries, 256 KiB) so
    multiline commands round-trip. Check ownership, type, link count and mode
    before reading it; hold a stable private lock while merging and replacing
    it with a private temporary file and `rename`. This lets simultaneous
    sessions add entries without truncating each other's history. If the home
    directory or files cannot be used, editing still has in-memory history.

## D-041 — slopsh UBSan trap builds and bounded lexer/parser corpus

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #10).
- **Problem:** Exercise the production lexer and parser under undefined-behaviour
  checks, with repeatable failures and strict time limits.
- **Choices:**
  - Rebuild all slopsh objects and the fault-injection wrappers with the D-017
    flags, link the UBSan sloplibc archive and run the ELF audit on both binaries.
    Run the same full host suite against them, and compare both across two
    clean builds in `repro-check`. These diagnostic binaries are host-only.
  - Use the regular `slopsh-ubsan -n` stdin path instead of a separate parser
    harness. This covers the lexer, the parser and the reader that collects
    multiline commands. A preflight checks that `-n` does not apply a
    redirection or run an `exit`. Disassembly checks for traps in both lexer
    and parser objects so traps in sloplibc alone cannot satisfy that check.
  - Use a fixed seed and a mix of byte sequences, token sequences, and valid,
    incomplete, truncated and mutated grammar. Each input gets a fresh process
    with a two-second timeout to isolate a crash or hang to one input; the
    entire test has a 90-second deadline. Check syntax outcomes on known-valid
    and known-incomplete cases; for the remaining inputs accept normal syntax
    success or rejection, with diagnostics only for rejection.

## D-042 — slopsh editor highlighting, suggestions and configuration

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #9).
- **Problem:** Improve the interactive prompt without adding a startup
  scripting interface or changing how scripts run.
- **Choices:**
  - Colour quotes, operators and comments during redraw. Use a lightweight
    lexical pass over the draft to carry quote state across physical lines.
    The display pass neither runs expansions nor decides whether input is valid.
    Both typed and suggested bytes still go through the editor's existing
    terminal-safe rendering, and ANSI codes do not consume cursor columns.
  - Suggest the newest history suffix that extends the draft's current line.
    Render it beyond the cursor so it stays out of the parser and the history
    until explicitly inserted with Right or Ctrl-F. Enter runs the edited text.
  - Use the SSI `key = value` format for per-user editor preferences at
    `$HOME/.slopsh.conf`: `highlight` and `suggestions`, each `on` by default.
    Read at most 4 KiB only when starting the interactive editor, with the
    same HOME check as history and with ownership, type, link count and
    write permissions checked on the opened file. Parse to a temporary
    configuration so a malformed line cannot partially apply a file.

## D-044 — slopsh editor: UTF-8 letters and review fixes

- **Date:** 2026-12-04 · **Status:** implemented (review follow-up to PRs #38–#41).
  Supersedes the "byte escapes for text" part of D-040 for narrow letters.
- **Problem:** Review of the Stage 5 editor found that letters outside ASCII
  (e.g. Polish ż, ó) were shown as `\xNN` and edited byte by byte; a NUL
  keystroke, which inserts nothing, made the whole visible command be rejected;
  the row drawing subtracted the prompt length from the terminal width without
  a guard, so a prompt as wide as the terminal would overflow a stack buffer
  (unreachable while prompts are fixed strings, but PS1 would expose it); Right
  inserted a whole history suggestion, including the part cut off by the
  screen edge; and an untrusted `.slopsh.conf` was ignored without a message.
- **Choices:**
  - Show a UTF-8 sequence as itself only if it is complete, in shortest form, and
    encodes a code point from a fixed list of one-cell ranges (U+00A0–U+02FF,
     U+0370–U+052F, U+1E00–U+1EFF, U+20A0–U+20BF, excluding U+00AD and
     U+0483–U+0489). Everything else stays an
    escape, so combining marks, wide characters, zero-width and bidirectional
    controls and C1 controls can neither misalign the cursor nor hide or
    reorder text. No Unicode width tables: the list covers European scripts
    and can grow when a use needs it. Valid sequences cannot overlap, so
    scanning forwards and backwards split a line identically; movement,
     deletion and the search query step over whole glyphs. An edit that joins
     a glyph across the cursor moves the cursor past it. Redraw a pending
     partial sequence when another key interrupts it, before echoing,
     accepting a suggestion or submitting the draft.
  - Ignore NUL keystrokes with a bell. Script and pipe input still reject NUL.
  - Use the plain line reader for a prompt over 200 bytes, and widen the
    assumed terminal so at least 11 cells remain; a row is at most 239 cells
    and 717 bytes, inside its 720-byte buffer.
  - Record how many bytes of a suggestion were drawn and insert only those.
  - Report every unusable `.slopsh.conf` except a missing one.

## D-101 — slopsh prompt configuration: data, not a startup script

- Renumbered from D-086 on 2026-12-07 because `main` allocated it to the resolver.
- **Date:** 2026-12-06 · **Status:** implemented (owner request; slopsh improvement).
- **Problem:** the interactive prompt was the fixed `slopsh$ `. A command's status and
  running time could only be found by typing `echo $?` or `times`, and the owner asked
  for a configurable left/right prompt with optional colours, without turning slopsh
  into a heavy `oh-my-zsh`-style startup framework.
- **Options considered:**
  - `PS1`/`PS2` expansion and an executable `~/.slopshrc`. Rejected: slopsh has no
    `PS1`, and sourcing an arbitrary script at startup is exactly the slow/plugin path
    D-042 avoided; it would also need command substitution in the prompt.
  - A new executable configuration language. Rejected: more parser surface, slower and
    harder to audit than the existing trusted `key = value` file.
  - Extend the existing `$HOME/.slopsh.conf` with declarative prompt settings. Chosen.
- **Choices:**
  - `~/.slopsh.conf` gains `prompt` and `prompt_right` templates, `prompt_status`
    (`nonzero`, `always`, `never`), `prompt_duration` (`on`/`off`),
    `prompt_duration_min_ms` (0 to 86,400,000, default 1000) and `prompt_colors`
    (`auto`, `on`, `off`). Unquoted values keep the old `#` comment rule; a quoted
    `"..."` value keeps spaces and `#` and accepts only `\\` and `\"` escapes.
  - Tokens are `{user}`, `{cwd}`, `{mark}`, `{status}`, `{duration}` and the style
    tokens `{bold}`, `{dim}`, `{red}`, `{green}`, `{yellow}`, `{blue}`, `{magenta}`,
    `{cyan}`, `{reset}`. `{{` and `}}` are literal braces. Unknown tokens and control
    bytes make the whole file invalid, as any other bad setting does; defaults return.
  - The built-in default stays `slopsh$ ` and the right prompt is empty, so scripts,
    `TERM=dumb` and existing users see no change. Prompt settings are read only when
    the editor starts, with the existing trusted-file checks.
  - `{cwd}` shortens `$HOME` to `~` and keeps the tail of a long path (up to 120
    cells) with a leading `...`. Dynamic values are copied cell by cell: a control
    byte or a non-narrow UTF-8 sequence becomes `?`, so a hostile directory name
    cannot move the cursor or change colours.
  - The right prompt is drawn at the right edge only when it fits; the editable row
    shrinks by its width plus one gap. It disappears when the terminal is narrow, when
    it has no visible semantic token, and on the `> ` continuation line. It never
    shows on `TERM=dumb`, scripts or pipes.
  - `{status}` is red when non-zero and green at zero; `{duration}` is yellow; `{user}`
    is bold, `{cwd}` blue and `{mark}` red for root and green otherwise. `auto` obeys
    `NO_COLOR` (any value, including empty) and `TERM=dumb`; `on` forces colours and
    `off` removes every prompt SGR sequence.
  - Duration is measured with `CLOCK_MONOTONIC` around `sh_execute`; it covers
    builtins, pipelines, foreground waits and command substitution, but not prompt
    drawing. It formats as `123ms`, `1.2s` or `1m02s`. Status and duration describe the
    last command that ran; a blank line does not replace them.
  - The prompt is rebuilt once per command, not per keystroke, into fixed buffers; it
    allocates nothing and starts no process. The user name is resolved once when the
    editor starts, the directory once per prompt, and `clock_gettime` is called twice
    per executed command. The editor recomputes no prompt during typing apart from the
    existing row redraw.
  - `slopsh/display.c` now owns the narrow-UTF-8 cell rules shared by the editor and
    the prompt, so ANSI SGR sequences consume zero cursor columns and a UTF-8 prompt
    keeps the cursor aligned. A prompt wider than 200 cells is cut off. The PR #99 review fix also bounds
    it by the real terminal width (capped at 240), minus 11 editing cells and
    one unused final column. The directory keeps its tail inside that budget,
    and UTF-8/SGR sequences remain whole. The editor never increases the
    reported width to fit a prompt; a too-small terminal or a shrink between
    prompt building and editor entry uses the plain reader.
  - `config/slop/slopsh-root.conf` is a documented example for `/root/.slopsh.conf`;
    it is not installed automatically by any image.
- **Why:** this gives the requested `user@directory`, status and duration display with
  one small parser extension and one fixed-buffer renderer. It keeps startup fast,
  makes the prompt data rather than code, and leaves the existing default, scripts and
  dumb terminals untouched.
- **Consequences:** `PS1`/`PS2` and executable startup files remain unsupported; the
  prompt configuration is not a shell script. The right prompt reserves space, so a
  very wide left prompt can hide it. A command killed between `sh_execute` and its
  clock read loses its duration for that prompt. The editor still reads the file once
  at startup, so a change needs a new shell.
- **Evidence (2026-12-06):** `make slopsh-test` PASS 169 tests and
  `make slopsh-test-ubsan` PASS 169 tests (report names in STATUS.md). The new cases
  cover the shipped root example, left/right rendering, `nonzero`/`always`/`never`,
  the one-second duration threshold, colours and `NO_COLOR`, invalid templates,
  a narrow terminal, a long UTF-8 directory, a quoted `#` and the reproducibility of
  `build/bin/slopsh`. `make analyze` PASS (187 C sources), `run-test-slopsh` PASS 49
  checks, `run-test-login` PASS 35 checks and `run-test-slopinit` PASS. The full
  `make check` could not run locally because the host has rustc 1.100.1 and the project
  pins 1.96.0 (D-065); CI run 47592728603 (2026-12-06) PASS both jobs: `make check`
  in 7 min 42 s and `make run-tests` in 6 min 26 s.

- **PR #99 review follow-up (2026-12-07):** merge `main` without rewriting shared
  history and keep the resolver's D-086 under its existing identifier. Prompt
  expectations derive the mark from the effective UID for ordinary-user/root CI.
  The geometry regression failed four cases before the width fix; it now verifies
  initial cell budgets, in-range cursor addresses, insertion, horizontal scrolling
  and the executed value on 20/80/240-column PTYs with narrow UTF-8 and colours.
  Tiny 1/11/12-column terminals are tested too. `make -j4 check` PASS, including
  171 tests in each shell build, analysis, audits, fuzzing and reproducibility.
  Final QEMU and CI evidence is recorded in STATUS.md.

## slopsh-001 — slopsh's own repository takes slopbox and spam from the SDK

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](../DECENTRALIZATION.md), phase 4); the details are proposed for review.
- **Problem:** almost every case of `slopsh-test` runs `slopbox`, and one runs `spam`. slopsh's
  own repository (D-249) has neither. The recipe there builds slopsh with `slopcc`.
- **Choice:**
  1. The suites ask for the target `slopsh-test-tools`. Here it builds both programs. In the new
     repository `settings.mk` unpacks `slopbox` from the SDK's test image and names the SDK's
     `spam`. Nothing is added to the SDK, and no case is skipped.
  2. The two programs are not audited again there: the audit needs the linker map, which the SDK
     does not have. They were audited when they were built, and the SDK's checksums cover them.
  3. The recipe compiles with `-O1`. Without it, the three tests of nested scripts with a 1 MiB
     stack fail (D-149); with it, the whole suite passes.
  4. The first release is 0.1.0, and that number is only in `settings.mk`, because
     `slopsh --version` prints the version of the language.
- **Alternatives:** the signed `slopbox` package needs a repository, keys and the network for
  every test run. The host's commands instead of `slopbox` would test another combination
  than Slopinux has. A recipe without `-O1`, as `slopbox` has, gives a shell that crashes on
  deeply nested scripts sooner.
- **Limits:** a new `slopbox` or `spam` reaches these tests only with a new SDK. The package is
  built by slopsh itself, so the first build on a system needs a slopsh that is already there;
  the images have one.

## Recorded in other files

- D-137 (Stage 8 #12 part 6): slopsh's Tab asks `spam completion` for the
  arguments of `spam` through a bounded helper run (`slopsh/complete-hook.c`).
  The record, its bounds and the open questions are in
  [docs/spam/DECISIONS.md](../spam/DECISIONS.md#d-137--spam-completion-the-slopsh-completion-hook-and-metapackages).
