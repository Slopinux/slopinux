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
answer limit. The terminal may impose a shorter line limit. There is no
streaming, local command execution, automatic file access or saved history.
Use `chat` to avoid putting questions in shell history. Check the provider's
model-specific retention and allowance terms.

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
