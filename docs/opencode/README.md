# OpenCode CLI experiment

Slopinux runs a native command-line client. The actual upstream `opencode run`
process and its tools run on the **host** in `build/opencode/work/`. Use only
with a trusted guest: this directory is not a sandbox, and the host account's
model usage and file permissions apply. There is no guest shell access for
the agent. No upstream executable, loader or third-party library is packaged.

On the host, as an ordinary user:

```sh
make opencode-package
make run-opencode KERNEL=/path/to/vmlinuz
```

The second command requires a configured OpenCode v2 CLI on PATH. Set
`OPENCODE_MODEL` on the host to choose a model explicitly, for example
`OPENCODE_MODEL=opencode/big-pickle make run-opencode KERNEL=/path/to/vmlinuz`.
Check [current free model availability](https://opencode.ai/docs/zen/) first.
For a native Go client with no host OpenCode, see [slopai](../slopai/README.md).

The demo boots
a temporary shell image with SPAM, the archive and its public key. Install
in the VM, then put SPAM's system profile on this test shell's PATH:

```sh
spam install /opencode.slpkg --key /publisher.pub
export PATH=/var/lib/spam/profiles/default/current/tree/bin:/bin
opencode --version
opencode run "Explain the Linux boot process"
echo hello | opencode run --stdin "Translate this into Polish"
spam remove opencode
slopctl poweroff
```

`--version` queries the host. Each `run` starts a fresh, noninteractive
invocation. `--stdin` appends a newline and guest text to the prompt. Limit:
4096 UTF-8 bytes combined, 65535 reply bytes including diagnostics, 150 s
host timeout. Use one command at a time; reboot after an interrupted frame.
There is no full-screen TUI, Desktop, streaming or permission dialog.

`build/opencode/overlay/` contains the installable pair `opencode.slpkg`
and `publisher.pub`. The local test signing key `build/opencode/publisher`
stays outside that directory. The package needs the demo's ttyS1 bridge.
The default image and public repository do not include it.

`make opencode-test` checks argument validation and framing. `make run-test-opencode
KERNEL=/path/to/vmlinuz` boots the guest, checks absence, installs, queries
the real host version, tests a piped prompt, removes and checks absence again.
It uses an isolated CLI home and a local deterministic provider instead of
a paid model.
