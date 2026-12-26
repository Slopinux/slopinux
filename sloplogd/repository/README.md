# sloplogd

The journal daemon of [Slopinux](https://github.com/Slopinux/slopinux). It collects what services
print, which `slopinit` sends it, and messages that any program writes to `/dev/log`, and keeps them
in `/var/log/slop/` with checksums, also over a restart. `sloplog` reads them. sloplogd is written
from scratch in C and needs only the Linux kernel.

[sloplogd/include/sloplogd.h](sloplogd/include/sloplogd.h) is the protocol, for every program that
writes to the journal or reads it. It only grows: other repositories pin the header at a release, and
an older one must keep working. So sloplogd is released before a program that uses something new.
[docs/sloplogd/DECISIONS.md](docs/sloplogd/DECISIONS.md) describes the format of the journal and
[docs/sloplogd/STATUS.md](docs/sloplogd/STATUS.md) what is missing.

The package has only the program. The service `logger` and `/etc/slop/sloplog.conf` belong to the
Slopinux images, which `Slopinux/slopinux` builds.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
