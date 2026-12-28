# The installer from packages

How a disk will be installed (D-284). Until the medium described here can be built from published packages,
`make iso` still makes the older installer, which copies a finished disk image (D-228).

## The medium

`scripts/locked_image.py` builds `slopinux-medium.iso` from a lock, like the other media (D-250). It needs the
repository `core` and `FILE.tar`, the metadata of `core` that `admin.py medium core FILE.tar` signs on the
server for 31 days. Keep that file with the lock, because without it nobody can build the same medium again.

```sh
python3 scripts/locked_image.py write medium packages/medium.lock https://spam.piwo.ovh/core \
    --ca CA.pem --name core --root-sha256 HEX --metadata FILE.tar \
    --spam SPAM --kernel VMLINUZ --loader build/slopboot/BOOTX64.EFI
python3 scripts/locked_image.py build medium packages/medium.lock https://spam.piwo.ovh/core \
    --ca CA.pem --metadata FILE.tar --out build/locked \
    --spam SPAM --kernel VMLINUZ --loader build/slopboot/BOOTX64.EFI
```

On the medium `slopinit` starts one service, [slopinstall](https://github.com/Slopinux/slopinstall). Its
documentation says what the medium must have in `/media` and what the installer does with it. The programs of
the medium are the packages of the lock too.

## The installed disk

| Place | From |
|---|---|
| partition 1, FAT | SlopBoot, its configuration and the kernel. In no package, so `spam upgrade` does not change them |
| partition 2, ext4 | the template, and then the packages of `slopbase` in `/var/lib/spam` |
| `/init`, `/bin/NAME` | links into the default SPAM profile. An upgrade or rollback changes the programs that are used; `/init` counts at the next boot |
| `/bin/ls` and the like | links to `/bin/slopbox` |
| `/bin/passwd` | a set-user-ID copy that the service `passwd` makes at boot, when the package `slopuser` is another one than at the last boot |
| `/etc` | the accounts and services of the template; they belong to the system, not to a package |

The medium's repository is not on the installed system. Its trusted state is, so `core` can be added with the same
fingerprint and must then be at least as new as on the medium:

```sh
spam repo add core https://spam.piwo.ovh/core --root-sha256 HEX
spam upgrade      # and `spam rollback` goes back to the packages before it
```

A broken package can stop the boot, and there is no menu entry yet for the packages before it.

## By hand

The script `slopinstall` is short and is the exact manual: each step is one command that can be typed in another
Slopinux with `slopdisk`, `spam` and the four files of `/media`. Its checks matter, above all that `slopdisk` refuses
a disk that is in use or not empty. Never type the commands for a disk with data.

## From the older installer

A disk of the older installer (D-228) has copies of the programs in `/bin` and no packages. There is no automatic
change to the new layout: copy your files away, install on another empty disk and copy them back. Nobody is known
to have such a disk outside a test.
