# Live SPAM test repositories

The original `main` endpoint and its archives were retired on 2026-12-20.
`core`, `extra`, `community` and `dev` are independent repositories at
`https://spam.piwo.ovh/<name>`. For the standalone
[slophello](https://github.com/Slopinux/slophello) package, use `dev`:

```sh
cp -L /etc/ssl/certs/GTS_Root_R4.pem ~/gts-root-r4.pem
chmod 0444 ~/gts-root-r4.pem
spam repo add dev https://spam.piwo.ovh/dev --root-sha256 c0254defa77f37ade7dad314b0b9c920fba4cd34678e47c3a66a501711fb5fc1 --ca ~/gts-root-r4.pem
# Once GitHub Actions has released the tag and the publisher has imported it:
spam update
spam install slophello
```

Only the package key is in the tag-restricted GitHub `dev` environment.
The server checks releases every five minutes and uses the pinned package
public key to verify the archive. It checks the package name, tag version,
architecture and dependencies before promoting a staged `dev` snapshot.
Only `dev` targets, snapshot and timestamp signing keys are on the server.
The root signing key stays with the owner. Never publish from an older local
copy of `dev`; the server maintains the current signing state.

## Historical `main` repository (retired)

The following record describes the old test setup. Its commands, fingerprints,
package inventory and publication plans do not apply to the live channels.

`https://spam.piwo.ovh` served a signed SPAM repository named `main`. This was
test infrastructure, not a production trust root: the keys were generated for
this repository and Slopinux crypto has had no independent review (AGENTS.md §8a).

## Contents

| Field | Value |
|---|---|
| URL | `https://spam.piwo.ovh/` |
| Repository name | `main` |
| Root metadata SHA-256 (the client's `--root-sha256`) | `3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb` |
| Root version / expiry | 1 / 2036-12-31T00:00:00Z |
| Targets, snapshot and timestamp | versions 5 / 5 / 5, expiring 2027-12-31T00:00:00Z |
| Package | `slopfetch` 0.1.0, 0.1.1 and 0.1.2 (`x86_64`); see [the package record](../slopfetch/README.md) |
| Package | `hello` 1.0.0, `x86_64`, archive SHA-256 `a4cddee0639158e197ee3acdd82a96d12e33d2b5d769cd2c2f2180e642821d74` (3,785 bytes) |
| Publisher key of the package | `0f5774b8f1681d6d159da3e6de670c0951eea39095155a37d3bf7b2461adf410` |
| TLS certificate | `piwo.ovh` leaf through Google Trust Services `WE1` to `GTS Root R4`; the anchor is the system's `GTS_Root_R4.pem` (SHA-256 `7e8b80d078d3dd77d3ed2108dd2b33412c12d7d72cb0965741c70708691776a2`). On some systems `/etc/ssl/certs/GTS_Root_R4.pem` is a symbolic link, which SPAM refuses: copy it to a regular file with `cp -L` and pass that copy |
| Private keys | Kept outside the repository in a 0700 directory (role keys and package key files); never uploaded or committed |

No offline backup of the private keys has been made; the key directory is the only copy.

The `hello` payload is `build/bin/slophello` (it prints `Slopinux slophello: boot ok`).

## Installing from it

As an ordinary user (the user scope):

```sh
# SPAM refuses the symlink in /etc/ssl/certs; take a regular copy first.
# A Slopinux image without ca-certificates needs the same PEM from a trusted
# host; check its SHA-256 against the table above before using it.
cp -L /etc/ssl/certs/GTS_Root_R4.pem ~/gts-root-r4.pem
chmod 0444 ~/gts-root-r4.pem
spam repo add main https://spam.piwo.ovh \
    --root-sha256 3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb \
    --ca ~/gts-root-r4.pem
spam update
spam install hello
hello
```

In the system scope, run the same commands in a root shell (not through `sudo`
with the user's `~/gts-root-r4.pem`, which is owned by the user and refused).
Copy the CA anchor to a root-owned path first, then put `--system` before each
command:

```sh
cp -L /etc/ssl/certs/GTS_Root_R4.pem /root/gts-root-r4.pem
chmod 0444 /root/gts-root-r4.pem
spam --system repo add main https://spam.piwo.ovh \
    --root-sha256 3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb \
    --ca /root/gts-root-r4.pem
spam --system update
spam --system install hello
```

The installed program is at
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
spam key generate KEYS/packages
spam package TREE --sign-key KEYS/packages --output OUT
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

`KEYS`, `REPO`, `TREE` and `OUT` are paths chosen by the publisher; `ROOT` is
the root metadata SHA-256 printed by `spam repo create` (the client's
`--root-sha256` in the table above).

`TREE/package.toml` is the package metadata (`hello`, 1.0.0, x86_64, MIT) and
`TREE/payload/bin/hello` is `build/bin/slophello`. The upload uses an explicit
allowlist: only versioned metadata and package archives first, then
`repository.json` last through a temporary file and a rename. `.lock` is a
publisher lock, and private keys, build files and symbolic links are not
uploaded. For example, with Bash, set `REPO` to the publisher's staging tree
and `PUBLIC` to an absolute path on the mounted destination. Use a trusted,
exclusive destination. For a remote transport replace the receiving `tar`
and the final copy and rename with their remote equivalents.

```bash
set -eo pipefail
: "${REPO:?}" "${PUBLIC:?}"
cd -- "$REPO"
files=(metadata/root/*.json metadata/snapshot/*.json metadata/targets/*.json packages/*.slpkg)
for file in "${files[@]}" repository.json; do
    [[ -f "$file" && ! -L "$file" ]] || exit 1
done
tar -cf - "${files[@]}" | tar -C "$PUBLIC" -xf -
cp repository.json "$PUBLIC/.repository.json.new"
mv "$PUBLIC/.repository.json.new" "$PUBLIC/repository.json"
```

## Publishing the slopcc packages (prepared, not done)

The owners decided on 2026-12-19 that the packages of Stage 8 #14n go into this repository
once their QEMU test passes (D-219, 326.b). Nothing has been signed or uploaded. A key
holder does it; agents hold no keys.

1. On the build host, from the commit to publish, with `make run-test-slopcc-package`
   passing: `make slopcc-packages`. It writes three prepared trees to
   `build/slopcc-packages/packages/`: `slopcc-bootstrap`, `slopcc` and `slophello`, each
   0.1.0 for `x86_64`.
2. Check them: `(cd build/slopcc-packages && sha256sum -c SHA256SUMS)`.
3. Sign them (`OUT` is an empty directory):

   ```sh
   for name in slopcc-bootstrap slopcc slophello; do
       spam package build/slopcc-packages/packages/$name \
           --sign-key KEYS/packages --output OUT
   done
   ```

   The same tree and key always give the same archive.
4. Publish the three `OUT/*.slpkg` in the staging `REPO` with `spam repo publish` and
   upload it, both as under "How this repository was made".
5. Add the packages and their SHA-256 to the table under "Contents".

These files are the ones the test requires `spam build` to make from source, byte for
byte, but a package signed this way is not marked as built locally (`[local-build]`,
D-133). `slophello` is the program already published as `hello`, built by slopcc instead
of GCC. Whether to publish it too, and whether the packages should come from `spam build`
instead, are open choices in D-219 (10 and 11).

## Updating and renewing

Keep using the same role keys and the same root; hand out the one
`--root-sha256` above. Download or keep a local copy of `REPO`, publish new
archives with `spam repo publish`, renew expiring roles with
`spam repo sign` (targets also needs snapshot and timestamp dates), and upload
the changed public files again with the allowlisted upload above: new versioned
files first, then `repository.json` through the temporary file and rename.
Verify the served SHA-256 values against the local files afterwards and delete
stale files explicitly when unpublishing. Do not upload the private keys: they
are only read by the publisher. The metadata must be renewed before
2027-12-31T00:00:00Z or clients will refuse it; the root stays valid until 2036.
The TLS anchor is pinned to GTS Root R4: if the certificate is reissued by
another CA, update the `--ca` file and tell clients to run `spam repo set-ca main
NEW-CA.pem`; the repository's own Ed25519 trust is unchanged. The current
certificate expires 2027-02-20; renewing it is outside the repository's control.

## Verified install

On 2026-12-13 a local check ran the user-scope commands above in a scratch state:
`repo add`, `update`, `install hello`, running the installed binary and
`spam check` all passed. A QEMU Slopinux image built for this check (slopinit,
slopnet, a virtio network card and `spam`) fetched the repository over the live
HTTPS URL with QEMU user networking, added it in the system scope, installed
`hello`, ran `/var/lib/spam/profiles/default/current/tree/bin/hello` as root,
then ran the same binary as `alice`; `scripts/run-qemu.sh test` reported
`PASS` (banner `spam-live-repo: alice: PASS`, clean poweroff, no kernel panic)
in 62 s under KVM; the same image rebuilt with the final key-file fixes passed
again in 63 s. The QEMU image and its build script were ad hoc and are not
committed, so this check cannot be rebuilt from the tree alone. The QEMU build
and log are under `build/test/spam-install-image` and `build/spam-live-repo`
(not committed).

## Security model

- The server holds only public repository files. The private role and package
  keys are kept by the publisher only, never uploaded and never in git.
- Clients verify the Ed25519 root, targets and package signatures and apply the
  repository rollback rules (D-091). A compromised server can deny service or
  serve stale or undeleted bytes, but cannot forge a package without the private
  keys. TLS protects transport privacy and authenticity only; it is not the
  package trust anchor.
- The repository is test infrastructure. Its keys were generated for this test,
  Slopinux crypto has had no independent review, and the repository must not be
  used as a production trust root. Back the key directory up offline: losing it
  means clients must add a new root fingerprint instead of renewing in place.
- The upload excludes the publisher's `.lock`. The key directory is mode 0700
  and no raw seed copy is kept.

## Key compromise and rotation

- **Server compromise:** the private keys are not on the server. Restore the
  public files from a known-good local copy, verify the root and package hashes,
  and treat the served bytes as untrusted until then. Clients' signatures and
  rollback rules still apply.
- **Package key compromised:** generate a new package key
  (`spam key generate KEYS/packages2`), publish new archives with
  `--publisher-key KEYS/packages2.pub`, and unpublish or replace the archives
  that must no longer be offered. Existing versions stay verifiable with the old
  public key recorded in their targets entry.
- **Role key compromised:** use `spam repo rotate-key` with the root key,
  `--expires root=DATE` and the replacement role key. With the required keys
  and expiry dates it re-signs the role and referencing metadata, so a separate
  `repo sign` is normally unnecessary. Clients follow the trusted root chain.
- **Root key compromised or lost:** with the single root key of this test repository
  there is no threshold recovery. A compromise needs a new root and a new
  fingerprint given to clients out of band; a lost root key cannot be recovered.
  This is one reason the repository is test infrastructure, not a production
  trust root.

## Package signing key format (fixed by D-146)

When this repository was first published, `spam key generate` wrote the 97-byte
role-key file (`slopinux-ed25519-private-key-v1\n` plus 64 hex digits and LF),
while `spam package --sign-key` and `spam build --sign-key` read only a raw
32-byte Ed25519 seed or 64 lowercase hex digits. The first package therefore
used a seed extracted from the generated key file; that raw copy was removed
after D-146 because the key file rebuilds the same archive.

D-146 makes `--sign-key` accept the 97-byte key file directly, so new packages
use `KEYS/packages` and no conversion:

```sh
spam package TREE --sign-key KEYS/packages --output OUT
```

The existing `hello` archive keeps the same publisher key and signature format.
The real `spam package` with `KEYS/packages` rebuilt that archive
byte-identically (SHA-256 `a4cddee0…821d74`), so the key file alone reproduces
the published package and no raw seed copy is kept.
