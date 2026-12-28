#!/usr/bin/env python3
"""Stand-in kernels for the host tests: a version and drivers, nothing that boots (D-283).

usage: kernelfixture.py DIR

Writes DIR/vmlinuz and its drivers to DIR/modules, for KERNEL and MODULES_ROOT. The network images of
the host tests need only the drivers' names and files, so `make check` fetches no kernel for them.
"""
from pathlib import Path
import sys


def kernel(path, release):
    data = bytearray(8192)
    data[0x202:0x206] = b'HdrS'
    data[0x206:0x208] = (0x20f).to_bytes(2, 'little')
    data[0x20e:0x210] = (0xe00).to_bytes(2, 'little')
    text = (release + ' (synthetic test kernel)').encode() + b'\0'
    data[0x1000:0x1000 + len(text)] = text
    path.write_bytes(data)


def module(release, name):
    data = bytearray(64)
    data[:6] = b'\x7fELF\x02\x01'
    data[16:18] = (1).to_bytes(2, 'little')
    data[18:20] = (62).to_bytes(2, 'little')
    return bytes(data) + f'{release}: {name}\n'.encode()


def network_modules(modules, release):
    """The drivers of slopnet's images as modules, one with a dependency."""
    directory = modules / release
    (directory / 'kernel').mkdir(parents=True)
    (directory / 'modules.dep').write_text(
        'kernel/pci_support.ko:\n'
        'kernel/virtio_pci.ko: kernel/pci_support.ko\n'
        'kernel/virtio_net.ko:\n')
    for name in ('pci_support', 'virtio_pci', 'virtio_net'):
        (directory / 'kernel' / f'{name}.ko').write_bytes(module(release, name))


def write(directory):
    """The variables that make a build use a stand-in in directory, which must not be there."""
    directory.mkdir(parents=True)
    kernel(directory / 'vmlinuz', 'host-test')
    network_modules(directory / 'modules', 'host-test')
    return {'KERNEL': str(directory / 'vmlinuz'), 'MODULES_ROOT': str(directory / 'modules')}


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__.split('\n\n')[1])
    write(Path(sys.argv[1]))
