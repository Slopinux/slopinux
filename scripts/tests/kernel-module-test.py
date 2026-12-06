#!/usr/bin/env python3
"""Exercise the real network image recipes with synthetic kernel/module fixtures.

No fixture is booted or loaded on the host. The generated run archive is extracted
under build/ and its module payloads are compared with the selected kernel's files.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get('BUILD', ROOT / 'build')).resolve()
MAKE = os.environ.get('MAKE', 'make')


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


class KernelModules(unittest.TestCase):
    def setUp(self):
        (BUILD / 'test').mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(prefix='kernel-modules-', dir=BUILD / 'test')
        self.addCleanup(self.tmp.cleanup)
        self.work = Path(self.tmp.name)
        self.modules = self.work / 'modules'
        self.env = dict(os.environ, MODULES_ROOT=str(self.modules))
        for name in ('MAKEFLAGS', 'MFLAGS'):
            self.env.pop(name, None)
        self.image = self.work / 'build/run-initramfs.cpio'
        self.kmods = self.work / 'build/kmods-net'

    def fixture(self, release, builtin=False):
        image = self.work / f'{release}.bzImage'
        kernel(image, release)
        directory = self.modules / release
        directory.mkdir(parents=True)
        if builtin:
            # A fully built-in kernel may have no modules.dep at all.
            (directory / 'modules.builtin').write_text(
                'kernel/virtio_pci.ko\nkernel/virtio_net.ko\n')
        else:
            names = ('pci_support', 'virtio_pci', 'virtio_net')
            (directory / 'modules.dep').write_text(
                'kernel/pci_support.ko:\n'
                'kernel/virtio_pci.ko: kernel/pci_support.ko\n'
                'kernel/virtio_net.ko:\n')
            (directory / 'kernel').mkdir()
            for name in names:
                (directory / 'kernel' / f'{name}.ko').write_bytes(module(release, name))
        return image

    def build(self, image, success=True):
        result = subprocess.run([
            MAKE, '--no-print-directory', '-o', str(BUILD / 'slopsh-initramfs.cpio'),
            '-o', str(BUILD / '.audit-slopnet'), f'BUILD={self.work / "build"}',
            f'BIN={BUILD / "bin"}', f'SLOPSH_INITRAMFS={BUILD / "slopsh-initramfs.cpio"}',
            f'SLOPNET_AUDIT={BUILD / ".audit-slopnet"}', f'KERNEL={image}',
            str(self.image)], cwd=ROOT, env=self.env, capture_output=True, text=True,
            timeout=30)
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        return result

    def extracted(self, tag):
        directory = self.work / tag
        subprocess.run([sys.executable, ROOT / 'scripts/mkcpio.py', '--extract',
                        self.image, directory], cwd=ROOT, check=True, capture_output=True)
        return directory / 'lib/modules'

    def test_switch_to_older_kernel_rebuilds_modules_and_archive(self):
        first = self.fixture('fixture-a')
        second = self.fixture('fixture-b')
        os.utime(first, (100, 100))
        os.utime(second, (1, 1))
        for index, (image, release) in enumerate(((first, 'fixture-a'),
                                                 (second, 'fixture-b'),
                                                 (first, 'fixture-a'))):
            self.build(image)
            modules = self.extracted(f'extract-{index}')
            self.assertEqual((modules / 'virtio_net.ko').read_bytes(), module(release, 'virtio_net'))
        unchanged = self.image.stat().st_mtime_ns
        self.build(first)
        self.assertEqual(self.image.stat().st_mtime_ns, unchanged, 'unchanged selection rebuilt archive')

    def test_built_in_drivers_allow_an_empty_load_order(self):
        image = self.fixture('fixture-builtin', builtin=True)
        self.build(image)
        first = self.extracted('builtin-first')
        self.assertEqual((first / 'load-order').read_bytes(), b'')
        # Switching back to built-ins must remove obsolete staged .ko files too.
        self.build(self.fixture('fixture-modular'))
        self.build(image)
        modules = self.extracted('builtin-extract')
        self.assertEqual((modules / 'load-order').read_bytes(), b'')
        self.assertEqual(list(modules.glob('*.ko')), [])
        self.assertEqual(list(self.kmods.glob('*.ko')), [])

    def test_modular_pci_transport_and_its_dependencies_are_in_the_image(self):
        image = self.fixture('fixture-pci')
        self.build(image)
        modules = self.extracted('pci-extract')
        self.assertEqual((modules / 'load-order').read_text().splitlines(),
                         ['pci_support.ko', 'virtio_pci.ko', 'virtio_net.ko'])
        for name in ('pci_support', 'virtio_pci', 'virtio_net'):
            self.assertEqual((modules / f'{name}.ko').read_bytes(), module('fixture-pci', name))

    def test_built_in_pci_transport_and_dependency_are_skipped(self):
        image = self.fixture('fixture-mixed')
        directory = self.modules / 'fixture-mixed'
        (directory / 'modules.dep').write_text(
            'kernel/virtio_net.ko: kernel/net_core.ko\n')
        (directory / 'modules.builtin').write_text(
            'kernel/virtio_pci.ko\nkernel/net_core.ko\n')
        self.build(image)
        modules = self.extracted('mixed-extract')
        self.assertEqual((modules / 'load-order').read_text(), 'virtio_net.ko\n')

    def test_missing_required_driver_is_rejected(self):
        image = self.fixture('fixture-missing')
        (self.modules / 'fixture-missing/modules.dep').write_text('kernel/virtio_net.ko:\n')
        result = self.build(image, success=False)
        self.assertIn('virtio_pci', result.stderr)
        self.assertFalse(self.image.exists())

    def test_module_dependency_cycle_is_rejected(self):
        image = self.fixture('fixture-cycle')
        (self.modules / 'fixture-cycle/modules.dep').write_text(
            'kernel/pci_support.ko: kernel/virtio_pci.ko\n'
            'kernel/virtio_pci.ko: kernel/pci_support.ko\n'
            'kernel/virtio_net.ko:\n')
        result = self.build(image, success=False)
        self.assertIn('dependency loop', result.stderr)
        self.assertFalse(self.image.exists())

    def test_switching_a_kernel_symlink_refreshes_the_image(self):
        first = self.fixture('fixture-link-a')
        second = self.fixture('fixture-link-b')
        alias = self.work / 'selected.bzImage'
        alias.symlink_to(first)
        self.build(alias)
        alias.unlink()
        alias.symlink_to(second)
        self.build(alias)
        modules = self.extracted('link-extract')
        self.assertEqual((modules / 'virtio_net.ko').read_bytes(),
                         module('fixture-link-b', 'virtio_net'))

    def test_replaced_selected_modules_refresh_the_archive(self):
        image = self.fixture('fixture-replace')
        self.build(image)
        for name in ('virtio_net', 'pci_support'):
            with self.subTest(module=name):
                path = self.modules / 'fixture-replace/kernel' / f'{name}.ko'
                old = path.stat()
                replacement = module('replacement', name)
                path.write_bytes(replacement)
                # A replacement may retain the source package's old timestamps.
                os.utime(path, ns=(old.st_atime_ns, old.st_mtime_ns))
                self.build(image)
                modules = self.extracted(f'replaced-{name}')
                self.assertEqual((modules / f'{name}.ko').read_bytes(), replacement)

    def test_changed_dependency_metadata_refreshes_the_archive(self):
        image = self.fixture('fixture-deps')
        self.build(image)
        directory = self.modules / 'fixture-deps'
        depfile = directory / 'modules.dep'
        old = depfile.stat()
        depfile.write_text(depfile.read_text().replace(
            'kernel/virtio_net.ko:\n',
            'kernel/virtio_net.ko: kernel/net_extra.ko\nkernel/net_extra.ko:\n'))
        (directory / 'kernel/net_extra.ko').write_bytes(module('fixture-deps', 'net_extra'))
        os.utime(depfile, ns=(old.st_atime_ns, old.st_mtime_ns))
        self.build(image)
        modules = self.extracted('deps-extract')
        self.assertEqual((modules / 'load-order').read_text().splitlines(),
                         ['pci_support.ko', 'virtio_pci.ko', 'net_extra.ko', 'virtio_net.ko'])
        self.assertEqual((modules / 'net_extra.ko').read_bytes(), module('fixture-deps', 'net_extra'))

    def test_changed_builtin_metadata_refreshes_the_archive(self):
        image = self.fixture('fixture-new-builtin')
        builtin = self.modules / 'fixture-new-builtin/modules.builtin'
        builtin.touch()
        self.build(image)
        old = builtin.stat()
        builtin.write_text('kernel/virtio_pci.ko\n')
        os.utime(builtin, ns=(old.st_atime_ns, old.st_mtime_ns))
        self.build(image)
        modules = self.extracted('new-builtin-extract')
        self.assertEqual((modules / 'load-order').read_text(), 'virtio_net.ko\n')
        self.assertEqual({p.name for p in modules.glob('*.ko')}, {'virtio_net.ko'})


if __name__ == '__main__':
    unittest.main(verbosity=2)
