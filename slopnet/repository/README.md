# slopnet

Configures and checks the network of [Slopinux](https://github.com/Slopinux/slopinux): links,
addresses, routes, the configuration at boot, a DHCP client, `ping`, name lookup and TCP
connections. `slopnet --help` lists the commands, and
[docs/slopnet/README.md](docs/slopnet/README.md) describes them, their output and the
configuration files. slopnet is written from scratch in C and needs only the Linux kernel.
[docs/slopnet/STATUS.md](docs/slopnet/STATUS.md) says what is missing.

The package has only the program. The unit that runs `slopnet up` at boot and the interface
files belong to the Slopinux images, which `Slopinux/slopinux` builds.

`make run-tests` boots Slopinux with a virtual network card, so it needs the modules of the
kernel that it boots, in `/lib/modules`.

[CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and release it.
