# sloplog

Reads the journal of [Slopinux](https://github.com/Slopinux/slopinux): what services print and what
programs write to `/dev/log`. It asks the journal daemon `sloplogd`, which must run, and only root
may do that. sloplog is written from scratch in C and needs only the Linux kernel.

```
sloplog [-u SERVICE] [-i IDENT] [-n COUNT] [-f]
```

`-u` shows only a service, `-i` only what named itself so in `/dev/log`, `-n` the last records, and `-f`
goes on with new ones. A message cannot control the terminal or pass for another record: its control
characters are shown as `\xHH`, and its further lines are indented.

`sloplogd.header` pins the protocol, which belongs to
[sloplogd](https://github.com/Slopinux/sloplogd).
[docs/sloplog/STATUS.md](docs/sloplog/STATUS.md) says what is missing.
[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
