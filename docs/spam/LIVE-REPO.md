# Live SPAM test repository

`https://spam.piwo.ovh` serves a signed SPAM repository named `main`. This is
test infrastructure, not a production trust root: the keys were generated for
this repository and Slopinux crypto has had no independent review (AGENTS.md §8a).

## Contents

| Field | Value |
|---|---|
| URL | `https://spam.piwo.ovh/` |
| Repository name | `main` |
| Root metadata SHA-256 (the client's `--root-sha256`) | `3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb` |
| Root version / expiry | 1 / 2036-12-31T00:00:00Z |
| Targets, snapshot and timestamp | versions 2 / 2 / 2, expiring 2027-12-31T00:00:00Z |
| Package | `hello` 1.0.0, `x86_64`, archive SHA-256 `a4cddee0639158e197ee3acdd82a96d12e33d2b5d769cd2c2f2180e642821d74` (3,785 bytes) |
| Publisher key of the package | `0f5774b8f1681d6d159da3e6de670c0951eea39095155a37d3bf7b2461adf410` |
| TLS certificate | `piwo.ovh` leaf through Google Trust Services `WE1` to `GTS Root R4`; the anchor is the system's `GTS_Root_R4.pem` (SHA-256 `7e8b80d078d3dd77d3ed2108dd2b33412c12d7d72cb0965741c70708691776a2`). On some systems `/etc/ssl/certs/GTS_Root_R4.pem` is a symbolic link, which SPAM refuses: copy it to a regular file with `cp -L` and pass that copy |
| Private keys | Kept outside the repository in a 0700 directory (role keys and package key files); never uploaded or committed |

The `hello` payload is `build/bin/slophello` (it prints `Slopinux slophello: boot ok`).

## Installing from it

As an ordinary user (the user scope):

```sh
# SPAM refuses the symlink in /etc/ssl/certs; take a regular copy first.
cp -L /etc/ssl/certs/GTS_Root_R4.pem ~/gts-root-r4.pem
chmod 0444 ~/gts-root-r4.pem
spam repo add main https://spam.piwo.ovh \
    --root-sha256 3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb \
    --ca ~/gts-root-r4.pem
spam update
spam install hello
hello
```

In the system scope, run the same commands as root with `--system` before the
command (`spam --system repo add …`, `spam --system update`, `spam --system
install hello`). The installed program is at
`/var/lib/spam/profiles/default/current/tree/bin/hello`; the login `PATH` of
every account includes that directory (D-093).

The `--ca` file is required because `https://` repositories name their trust
anchor explicitly (D-120); it must be a regular file, not a symbolic link, and
the repository's own Ed25519 metadata and package signature are independent of
the TLS certificate.

## How this repository was made

The role keys and the package key were generated once, then the repository was
created and published with the real publisher commands:

```sh
spam key generate KEYS/root
spam key generate KEYS/timestamp
spam key generate KEYS/snapshot
spam key generate KEYS/targets
spam key generate KEYS/packages          # 97-byte role-key file; see the gap below
# KEYS/packages.seed is the raw 32-byte seed of KEYS/packages (the 64 hex digits
# after the header line): required by `spam package --sign-key`.
spam package TREE --sign-key KEYS/packages.seed --output OUT
spam repo create REPO --name main \
    --role-key root=KEYS/root.pub --role-key timestamp=KEYS/timestamp.pub \
    --role-key snapshot=KEYS/snapshot.pub --role-key targets=KEYS/targets.pub \
    --expires root=2036-12-31T00:00:00Z --expires targets=2027-12-31T00:00:00Z \
    --expires snapshot=2027-12-31T00:00:00Z --expires timestamp=2027-12-31T00:00:00Z \
    --signing-key KEYS/root --signing-key KEYS/timestamp \
    --signing-key KEYS/snapshot --signing-key KEYS/targets
spam repo publish REPO OUT/hello-1.0.0-x86_64.slpkg --root-sha256 ROOT \
    --publisher-key KEYS/packages.pub \
    --expires targets=2027-12-31T00:00:00Z --expires snapshot=2027-12-31T00:00:00Z \
    --expires timestamp=2027-12-31T00:00:00Z \
    --signing-key KEYS/targets --signing-key KEYS/snapshot --signing-key KEYS/timestamp
```

`TREE/package.toml` is the package metadata (`hello`, 1.0.0, x86_64, MIT) and
`TREE/payload/bin/hello` is `build/bin/slophello`. The upload copies only the
public repository files; `.lock` is a publisher lock and is not uploaded:

```sh
# Upload the public files with the publisher's own transport:
# metadata/root/*.json metadata/snapshot/*.json metadata/targets/*.json
# and packages/*.slpkg first, then repository.json through a temporary file
# and a rename. Never upload .lock, private keys, build files or symlinks.
```

## Updating and renewing

Keep using the same role keys and the same root; hand out the one
`--root-sha256` above. Download or keep a local copy of `REPO`, publish new
archives with `spam repo publish`, renew expiring roles with
`spam repo sign` (targets also needs snapshot and timestamp dates), and upload
the changed public files again. Do not upload the private keys: they are only read by the publisher. The metadata must be renewed before
2027-12-31T00:00:00Z or clients will refuse it; the root stays valid until 2036.

## Verified install

On 2026-12-13 a local check ran the user-scope commands above in a scratch state:
`repo add`, `update`, `install hello`, running the installed binary and
`spam check` all passed. A QEMU Slopinux image built for this check (slopinit,
slopnet, a virtio network card and `spam`) fetched the repository over the live
HTTPS URL with QEMU user networking, added it in the system scope, installed
`hello`, ran `/var/lib/spam/profiles/default/current/tree/bin/hello` as root,
then ran the same binary as `alice`; `scripts/run-qemu.sh test` reported
`PASS` (banner `spam-live-repo: alice: PASS`, clean poweroff, no kernel panic)
in 62 s under KVM. The QEMU build and log are under
`build/test/spam-install-image` and `build/spam-live-repo` (not committed).

## Known gap: the package signing key format

`spam key generate` writes the 97-byte repository role-key file
(`slopinux-ed25519-private-key-v1\n` plus 64 hex digits and LF), while
`spam package --sign-key` and `spam build --sign-key` read a raw 32-byte
Ed25519 seed or 64 lowercase hex digits with an optional final newline. The
publisher walkthrough therefore shows `--publisher-key` but never says how to
make the package signing key. The live repository extracted the seed from the
generated key file:

```sh
tail -n 1 KEYS/packages | tr -d '\n' | xxd -r -p > KEYS/packages.seed
```

and the public half was checked to match `KEYS/packages.pub`. This is a
documentation/UX gap reported to the owners; changing the format or adding a
publisher-key mode is an owner decision, not silently done here.
