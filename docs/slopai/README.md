# slopai — native coding chat for OpenCode Go

`slopai` runs in Slopinux and connects directly to `opencode.ai` over TLS
1.3. You need a [Go subscription](https://opencode.ai/docs/go/) and an
API key for that workspace from [Console](https://opencode.ai/console)
for chat. The model catalog is public. Console's [free-tier chat
models](https://opencode.ai/docs/zen/) require official OpenCode; see
the [separate host-backed demo](../opencode/README.md) for those.

## Try it

On the build host as an ordinary user:

```sh
make run-slopai KERNEL=/path/to/vmlinuz
```

In the temporary Slopinux VM:

```sh
spam install /slopai.slpkg --key /publisher.pub
export PATH=/var/lib/spam/profiles/default/current/tree/bin:/bin
slopai models
slopai chat kimi-k3
```

Enter the API key only at the hidden prompt. Type a question and press
Enter. `/new` clears history and rotates the session ID. `/quit` exits.
Use any chat ID returned by `models` without the `opencode-go/` prefix.
For a single request and cleanup:

```sh
slopai ask kimi-k3 "Explain a Linux file descriptor"
spam remove slopai
slopctl poweroff
```

The client sends only the conversation, with up to eight previous
question/answer pairs (128 KiB encoded), a 16 KiB prompt limit and 64 KiB
answer limit. The terminal may impose a shorter line limit. `chat` and
`ask` have no tools. There is no streaming or saved history.
Use `chat` to avoid putting questions in shell history. Check the provider's
model-specific retention and allowance terms.

## Local tools (0.3.0)

Start in the directory you want to work in and choose a Go model with
function calling:

```sh
slopai agent kimi-k3
```

For example, ask: `List this directory, read README.md and summarize the build steps.`
Only structured `read_file` and `shell` requests are actionable. By default SlopAI
shows the path or exact command and asks `Execute locally? [yes/no]`.
Only `yes` runs it. Review the escaped result and answer `Send this result
to Go? [yes/no]`. Declining sends a refusal instead of the contents. It
does not undo a command. Approved results remain in the conversation until
eviction, `/new` or `/quit`. Each tool round uses another Go request.

To automatically execute calls and send their results for this process:

```sh
slopai agent kimi-k3 --yolo
```

`slopai --yolo agent kimi-k3` also works. The startup banner shows the UID.
Commands, file paths and results stay visible. `/new` resets history but
keeps this mode; exit and restart without the flag to restore confirmations.
In the demo this gives the model root shell access in the guest. The content
of files and shell output can go to Go without review. The API key is still
required; `--key-file` avoids typing it at startup.

- `read_file` accepts a relative path to a single-link regular UTF-8 file
  under the current directory, without symlinks or `..`, up to 16 KiB.
- `shell` runs the displayed command as the current user, **root in the demo**.
  It can read or change other files, redirect output, and use the network
  independently of result sharing. This is not a sandbox. Review the entire
  command before approving. Each invocation gets a fresh `/bin/slopsh -c`,
  minimal `PATH` and `TERM`, no terminal input, a 15-second deadline and
  a 16 KiB combined stdout/stderr limit. The client stops the shell process
  group on timeout or excess output; avoid background jobs.
- Both modes allow 32 calls per prompt. Tool arguments are limited to 2048
  bytes on one line. At 32 calls, a batch larger than the remaining budget,
  or 256 KiB of current-turn context, SlopAI requests a final answer without
  tools and returns to `you>`. The next prompt has a fresh budget.

## Package and tests

`make slopai-package` creates `build/slopai/overlay/slopai.slpkg` and
`publisher.pub`. The signing key stays under `build/slopai/` outside the
overlay. For another installation, provide a trusted CA PEM as `/etc/slopai.pem`
or pass `--ca PATH` before the command. The demo copies GTS Root R4 from
the host; `SLOPAI_CA` overrides its source. For noninteractive use,
`slopai --key-file PATH ask MODEL "question"` reads a single-line key from
a private regular file owned by the caller (mode 0600, trusted directories).
The key is never a command-line argument.

`make slopai-test` runs host checks. With `KERNEL=...`, `make run-test-slopai`
uses a disposable HTTPS fixture and dummy key, and `make run-live-slopai`
uses the real public catalog. Neither consumes a paid chat request.
