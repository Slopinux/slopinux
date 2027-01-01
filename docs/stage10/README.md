# The installer

How a disk is installed from packages (D-284).

## The medium

`scripts/locked_image.py` builds `slopinux.iso` from a lock, like the other media (D-250), and
`make image-locks` and `make locked-images` do it for all of them
([steps](../DECENTRALIZATION.md#the-first-released-images)). It needs the repository `core` and
`SPAM_METADATA=FILE.tar`, the metadata of `core` that `admin.py medium core FILE.tar` signs on the server for 31 days.
That file is `packages/medium.tar`, beside the locks, because without it nobody can build the same medium again.

`make iso` makes a medium for a virtual machine, with the packages of this tree in version 0.0.0 and keys that
are thrown away. Because its `/media/core.sha256` differs from `[core].root_sha256` in `/etc/spam/channels.toml`,
both `slopinstall` (D-295) and `add-core` (D-291) keep it isolated: a system from it never enables or gets updates
from the official `core`.

On the medium `slopinit` starts the background `network` service (`slopnet` DHCP, D-295) and asks on the screen and
on the serial console `ttyS0`. Where somebody presses Enter first it starts
[slopinstall](https://github.com/Slopinux/slopinstall). The medium also carries `/etc/spam/channels.toml` and
`/etc/slop/gts-root-r4.pem` so `slopinstall` can optionally enable official channels and install extra packages when
online, falling back to an offline `core`-only install when no network is available. Its documentation says what the
medium must have in `/media` and what the installer does with it. The programs of the medium are the packages of the
lock too.

## The installed disk

| Place | From |
|---|---|
| partition 1, FAT | SlopBoot, its configuration and the kernel, with its licence and the address of its source in `licenses/linux/` (D-289). `licenses/README.txt` says where the licences of the rest are (D-294). In no package, so `spam upgrade` does not change them |
| partition 2, ext4 | the template, and then the packages of `slopbase` in `/var/lib/spam` |
| `/init` | until the accounts are made: a script that asks on both consoles and starts `slopsetup` (D-290) |
| `/init`, `/bin/NAME` | links into the default SPAM profile. An upgrade or rollback changes the programs that are used; `/init` counts at the next boot. `/bin/login-verify` is one of them, for `slopgfx login` when `slopgfx` is installed later |
| `/bin/ls` and the like | links to `/bin/slopbox` |
| `/bin/passwd` | a set-user-ID copy that the service `passwd` makes at boot, when the package `slopuser` is another one than at the last boot |
| `getty` on `tty1` and `ttyS0` | the services `getty-vga` and `getty-serial`. Without a serial port the second one only waits |
| `/etc` | the accounts and services of the template; they belong to the system, not to a package |

The medium's repository is not on the installed system. Its trusted state is, so the online `core` must be at least as new
as on the medium. The system gets its address with DHCP at boot, and at the first connection it adds `core` (D-291). Then
`spam update` asks for new versions, `spam upgrade` installs them, and `spam rollback` goes back to the packages before it.

The boot entry finds the disk by the identifier in its partition table, so the disk may have any name. It also sets what
the kernel leaves to a distribution (D-292).

| File in `/etc` | What for |
|---|---|
| `/etc/slop/slopnet/eth0.conf` | `method = dhcp`, or [a fixed address](https://github.com/Slopinux/slopnet/blob/main/docs/slopnet/README.md#files). It also counts for `usb0`, if there is no `eth0` and no `usb0.conf` |
| `/etc/slop/core-repository` | what `spam repo add` gets when `core` was not enabled online during installation. The service tries until it works, and `/run/add-core` has the last error |
| `/etc/slop/gts-root-r4.pem` | the certificate for `spam.piwo.ovh` |
| `/etc/spam/channels.toml` | the official SPAM channel catalog (`core`, `extra`, `community`, `dev`) used by `spam repo enable` / `disable` (D-295). Systems installed before D-295 do not get this file via `spam upgrade` and can add it by hand as `root:root` mode `0644` from `config/slop/installed/channels.toml` |

If a file in `slopnet` has a mistake, the service `network` is `failed` and is not tried again. `sloplog -u network` says
why. After the correction: `slopctl start network`.

It adds `core` only once. By hand it is `. /etc/slop/core-repository` and then `spam repo add "$@"`.

A broken package can stop the boot, and there is no menu entry yet for the packages before it.

## By hand

The script `slopinstall` is short and is the exact manual: each step is one command that can be typed in another
Slopinux with `slopdisk`, `spam` and the four files of `/media`. Its checks matter, above all that `slopdisk` refuses
a disk that is in use or not empty. Never type the commands for a disk with data.

## From the first installer

A disk of the first installer (D-228), which copied a finished disk image, has copies of the programs in `/bin` and no packages. There is no automatic
change to the new layout: copy your files away, install on another empty disk and copy them back. Nobody is known
to have such a disk outside a test.
