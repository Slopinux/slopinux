# slopctl

Controls the services of [Slopinux](https://github.com/Slopinux/slopinux). It asks `slopinit`, the first
process, and only root may do that. slopctl is written from scratch in C and needs only the Linux kernel.

```
slopctl list
slopctl status|start|stop|restart|disable NAME
slopctl enable [--now] NAME
slopctl reload [NAME]
slopctl poweroff|reboot
```

`slopinit.header` pins the protocol, which belongs to
[slopinit](https://github.com/Slopinux/slopinit).
[docs/slopctl/STATUS.md](docs/slopctl/STATUS.md) says what is missing.
[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
