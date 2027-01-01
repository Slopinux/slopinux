"""Verify the root trees of the images and the disk contract shared by firmware and Linux."""
import itertools
import os
from pathlib import Path
import shutil
import stat
import struct
import sys
import tempfile
import tomllib
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import image_contents
import image_report
import release
import stage10


def without_tools(*command, **_):
    """In place of stage10.run: only makes the file that the command would write."""
    if command[0] in ("env", "xorriso"):
        Path(command[-1 if "-extract" in command else -2]).touch()


class Layout(unittest.TestCase):
    def test_live_tree(self):
        binaries = Path(sys.argv[0]).resolve().parents[2] / "build"
        with tempfile.TemporaryDirectory(dir=binaries) as tmp:
            work = Path(tmp)
            for name in ("slopinit slopctl sloplogd sloplog slopbox slopsh getty login "
                         "passwd slopuser slopnet spam slopgfx login-verify").split():
                (work / "bin").mkdir(exist_ok=True)
                (work / "bin" / name).write_text(name)
            (work / "kmods-gpu").mkdir()
            (work / "kmods-gpu/load-order").write_text("psmouse.ko\n")
            (work / "kmods-gpu/psmouse.ko").write_bytes(b"fixture")
            conf = work / "config/slop"
            units = conf / "services-vga/available"
            units.mkdir(parents=True)
            (conf / "live").mkdir()
            (conf / "gfx/bin").mkdir(parents=True)
            (conf / "installed").mkdir()
            for name in ("sloplog.conf", "services-vga/available/logger.conf", "installed/terminals.conf",
                         "installed/terminals", "installed/hosts",
                         "live/live-session", "gfx/bin/load-gpu-modules",
                         "services-vga/available/shell.conf", "live/welcome.conf", "live/motd"):
                path = conf / name
                path.write_bytes((stage10.ROOT / "config/slop" / name).read_bytes())
                path.chmod(0o600)
            with patch.object(stage10, "ROOT", work):
                tree, _ = stage10.system_tree(stage10.LIVE, work, work)
            self.assertEqual((tree / "init").read_text(), "slopinit")
            enabled = tree / "etc/slop/services/enabled"
            self.assertEqual({p.name for p in enabled.iterdir()},
                             {"logger.conf", "shell.conf", "terminals.conf", "welcome.conf"})
            self.assertIn("tty = tty1", (enabled / "shell.conf").read_text())
            self.assertIn("arg = /bin/live-session", (enabled / "shell.conf").read_text())
            self.assertEqual((tree / "bin/slopui").readlink(), Path("slopgfx"))
            session = (tree / "bin/live-session").read_text()
            self.assertIn("if ! slopgfx desktop --live terminal 2>/run/live-desktop-started/error", session)
            self.assertIn("Retry: slopgfx desktop --live terminal", session)
            self.assertEqual((tree / "lib/modules/psmouse.ko").read_bytes(), b"fixture")
            for path in [tree / "bin/slopgfx", tree / "bin/login-verify",
                         tree / "bin/load-gpu-modules", tree / "lib", tree / "lib/modules"]:
                self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o755, path)
            for path in [tree / "etc/motd", tree / "bin/live-session",
                         *(tree / "lib/modules").iterdir(), *enabled.iterdir()]:
                self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o644, path)
            self.assertFalse((tree / "disk.img").exists())
            self.assertFalse([*tree.rglob("slopsetup*"), *tree.rglob("slopinstall*")])

    def test_licences(self):
        """The boot partition has the licence of everything, and says where the kernel's source is (D-289, D-294)."""
        with tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp:
            work = Path(tmp)
            kernel = work / "kernel/vmlinuz"
            kernel.parent.mkdir()
            texts = {"vmlinuz": "kernel", "COPYING": "copying\n", "GPL-2.0": "gpl\n",
                     "kernel.lock": f"{'a' * 64} https://source.invalid/linux-7.4.tar.xz\n",
                     "pinned": f"{'b' * 64} https://site.invalid/kernel/releases/download/v7.4-1/k.tar.gz\n"
                               f"{'c' * 64}  vmlinuz\n"}
            for name, text in texts.items():
                (kernel.parent / name).write_text(text)
            (work / "loader").touch()
            made = work / "made"
            made.mkdir()
            with patch.object(stage10, "run") as run, patch.object(image_report, "audit", return_value="-"):
                report = stage10.Report(work)
                stage10.esp(made, str(kernel), work / "loader", report)
            # With a whole folder mcopy takes the order in which this computer's file system lists it, and the
            # image is another one on another computer. So each file and folder is written by itself.
            written = [(call.args[0], call.args[-1]) for call in run.call_args_list if call.args[0] != "mkfs.fat"]
            self.assertEqual(written, [
                ("mmd", "::/EFI"), ("mmd", "::/EFI/BOOT"), ("mcopy", "::/EFI/BOOT/BOOTX64.EFI"),
                ("mmd", "::/licenses"), ("mcopy", "::/licenses/README.txt"),
                ("mmd", "::/licenses/linux"), ("mcopy", "::/licenses/linux/COPYING"),
                ("mcopy", "::/licenses/linux/GPL-2.0"), ("mcopy", "::/licenses/linux/SOURCE.txt"),
                ("mmd", "::/licenses/rust"), ("mcopy", "::/licenses/rust/LICENSE-MIT"),
                ("mcopy", "::/licenses/rust/Unicode-3.0.txt"),
                ("mmd", "::/licenses/slopinux"), ("mcopy", "::/licenses/slopinux/LICENSE"),
                ("mcopy", "::/slopboot.conf"), ("mcopy", "::/vmlinuz")])
            place = made / "fat/licenses/linux"
            self.assertEqual({path.name for path in place.iterdir()}, {"COPYING", "GPL-2.0", "SOURCE.txt"})
            self.assertEqual((place / "GPL-2.0").read_text(), "gpl\n")
            source = (place / "SOURCE.txt").read_text().splitlines()
            for line in ("https://site.invalid/kernel/releases/tag/v7.4-1",
                         "https://source.invalid/linux-7.4.tar.xz", "a" * 64):
                self.assertIn(line, source)
            place = made / "fat/licenses"
            self.assertEqual((place / "slopinux/LICENSE").read_bytes(), (stage10.ROOT / "LICENSE").read_bytes())
            self.assertIn("The Rust Project Contributors", (place / "rust/LICENSE-MIT").read_text())
            self.assertIn("UNICODE LICENSE V3", (place / "rust/Unicode-3.0.txt").read_text())
            readme = (place / "README.txt").read_text()
            for name in ("slopinux/LICENSE", "linux/", "rust/LICENSE-MIT", "rust/Unicode-3.0.txt"):
                self.assertIn(f"\n{name} ", readme)
            # A kernel of the build host has none of these files. Its image is only for a test.
            (kernel.parent / "pinned").unlink()
            self.assertEqual(stage10.notices(kernel), {})

    def test_no_boot_program(self):
        """Only the program of mkfs.fat goes from the boot sector and its copy (D-294)."""
        with tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp:
            fat = Path(tmp) / "fat"
            before = bytearray(b"\xff" * 512 * 8)
            before[50:52] = before[6 * 512 + 50:6 * 512 + 52] = (6).to_bytes(2, "little")
            fat.write_bytes(before)
            stage10.no_boot_program(fat)
            for sector in (0, 6):
                before[sector * 512 + 90:sector * 512 + 510] = bytes(420)
            self.assertEqual(fat.read_bytes(), before)

    def test_root_tree(self):
        build = stage10.ROOT / "build"
        build.mkdir(exist_ok=True)
        commands = [name for name, package in release.BASE_COMMANDS.items()
                    if package == "slopbox" and name != "slopbox" and name not in stage10.COMING_COMMANDS]
        for mask, builder in ((0o077, 0o022), (0o002, 0o022), (0o022, 0o077), (0o022, 0o002)):
            with self.subTest(source=oct(mask), builder=oct(builder)), tempfile.TemporaryDirectory(dir=build) as tmp:
                work = Path(tmp)
                previous = os.umask(mask)
                try:
                    binaries = work / "bin"
                    binaries.mkdir()
                    for name in ("slopinit slopctl sloplogd sloplog slopbox slopsh getty login "
                                 "passwd slopuser slopnet spam login-verify slopsetup").split():
                        (binaries / name).touch(mode=0o777)
                    for source in stage10.configuration(stage10.DISK).values():
                        path = work / source.relative_to(stage10.ROOT)
                        path.parent.mkdir(parents=True, exist_ok=True)
                        path.touch()
                    os.umask(builder)
                    with patch.object(stage10, "ROOT", work), patch.object(stage10, "run"), \
                            patch.object(image_report, "audit", return_value="-"):
                        stage10.rootfs(stage10.DISK, 256, work, work, stage10.Report(work))
                finally:
                    os.umask(previous)
                tree = work / "root"
                links = {p.name: os.readlink(p) for p in (tree / "bin").iterdir() if p.is_symlink()}
                self.assertEqual(links, dict.fromkeys(commands, "slopbox"))
                for path in [tree, *tree.rglob("*")]:
                    if path.is_symlink():
                        continue
                    name = path.relative_to(tree).as_posix()
                    program = name.startswith(("bin/", "libexec/")) or name == stage10.FIRST_BOOT
                    default = 0o755 if path.is_dir() or program else 0o644
                    mode = {"root": 0o700, "var/log/slop": 0o700, "var/lib/slop": 0o700,
                            "tmp": 0o1777, "etc/shadow": 0o600, "bin/passwd": 0o4755}.get(name, default)
                    self.assertEqual(stat.S_IMODE(path.stat().st_mode), mode, name)

    def test_checkout_modes(self):
        """A checkout made with another umask gives the same trees (D-247)."""
        with tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp:
            work = Path(tmp)
            for image in (stage10.STAGE6, stage10.DISK, stage10.LIVE):
                for name in (image.init, *image.programs.split()):
                    (work / name).touch()
            (work / "load-order").touch()
            shutil.copytree(stage10.ROOT / "config/slop", work / "config/slop")
            for path in (work / "config").rglob("*"):
                path.chmod(0o700 if path.is_dir() else 0o600)
            for image in (stage10.STAGE6, stage10.DISK, stage10.LIVE):
                modes = []
                for root in (stage10.ROOT, work):
                    with patch.object(stage10, "ROOT", root):
                        stage10.prepare_tree(image, work / "root", work, modules=work)
                    modes.append({path.relative_to(work / "root").as_posix():
                                  oct(path.lstat().st_mode)
                                  for path in (work / "root").rglob("*")})
                self.assertEqual(*modes)
                self.assertEqual(modes[0]["etc/slop/services/available"], oct(0o40755))

    def test_placed_files(self):
        """The returned list is what the tree holds, for every image and both places to take
        programs from (D-247)."""
        images = {"stage6": stage10.STAGE6, "disk": stage10.DISK, "live": stage10.LIVE}
        for (label, image), installed in itertools.product(images.items(), (False, True)):
            with self.subTest(image=label, installed=installed), \
                    tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp:
                work = Path(tmp)
                programs = {image.init, *image.programs.split()}
                sources = {name: work / "programs" / name for name in programs}
                if installed:
                    sources = {name: work / "programs/bin" / name for name in programs}
                    for name in programs & {"passwd", "slopsetup"}:
                        sources[name] = work / "programs/libexec" / name
                for name, source in sources.items():
                    source.parent.mkdir(parents=True, exist_ok=True)
                    source.write_text(name)
                (work / "load-order").write_text("psmouse.ko\n")
                (work / "psmouse.ko").write_bytes(b"fixture")
                tree = work / "root"
                (tree / "old").mkdir(parents=True)
                placed = stage10.prepare_tree(image, tree, work / "programs",
                                              installed=installed, modules=work)
                files = {path.relative_to(tree).as_posix(): path for path in tree.rglob("*")
                         if path.is_file() and not path.is_symlink()}
                self.assertEqual(len(placed), len(files))
                self.assertEqual({file.path for file in placed}, files.keys())
                self.assertFalse((tree / "old").exists())
                for file in placed:
                    path = files[file.path]
                    source = file.source.read_bytes() if file.source else b""
                    text = image.text.get(file.path, "").encode()
                    self.assertEqual(path.read_bytes(), source + text, file.path)
                    self.assertEqual(stat.S_IMODE(path.stat().st_mode), file.mode, file.path)
                    setuid = file.path == "bin/passwd" and label != "live"
                    self.assertEqual(bool(file.mode & 0o6000), setuid, file.path)
                self.assertEqual((tree / "bin/passwd").read_text(), "passwd")
                if label == "disk":  # both consoles are asked before slopsetup starts (D-290)
                    self.assertEqual((tree / "libexec/slopsetup").read_text(), "slopsetup")
                    first = tree / os.readlink(tree / "init").removeprefix("/")
                    self.assertEqual(first.resolve(), (tree / stage10.FIRST_BOOT).resolve())
                    self.assertIn("exec /libexec/slopsetup ", first.read_text())
                else:
                    self.assertEqual((tree / "init").read_text(), image.init)

                # A missing program is noticed before the old tree is touched.
                before = tree.stat()
                sources["passwd"].unlink()
                with self.assertRaises(FileNotFoundError) as caught:
                    stage10.prepare_tree(image, tree, work / "programs", installed=installed,
                                         modules=work)
                self.assertEqual(caught.exception.filename, str(sources["passwd"]))
                self.assertEqual(tree.stat(), before)

    def test_audited(self):
        """The audit gets every program of the media, also one that is no ELF file (D-251)."""
        def expected(image):
            init = "libexec/slopsetup" if image is stage10.DISK else "init"
            return {init, *(f"bin/{name}" for name in image.programs.split())}

        for make, programs in ((stage10.disk, expected(stage10.DISK)),
                               (stage10.live_iso, expected(stage10.LIVE))):
            with self.subTest(medium=make.__name__), \
                    tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp:
                build, work = Path(tmp), Path(tmp, "work")
                for path in (build / "bin", build / "kmods-gpu", work):
                    path.mkdir()
                for path in ("kmods-gpu/load-order", "kernel", "loader",
                             *(f"bin/{Path(place).name}" for place in image_report.OWNER)):
                    (build / path).touch()
                audited = []
                with patch.object(stage10, "run", without_tools), \
                        patch.object(image_report, "audit", lambda path: audited.append(path) or "-"):
                    make(work, build, build / "kernel", build / "loader")
                self.assertEqual(sorted("/".join(path.relative_to(work).parts[1:])
                                        for path in audited), sorted(programs))

    def test_installed_report(self):
        """The installer has a report of the template of the disk in it, which must be about that
        template (D-251), and the list of all links of the template (D-284). The audit gets the
        programs of the installer, and those that the links of the template lead to."""
        audited = []
        with tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp, \
                patch.object(stage10, "run", without_tools), \
                patch.object(image_report, "audit", lambda path: audited.append(path) or "-"):
            build = Path(tmp)
            for path in ("bin", "media", "one", "two", "three"):
                (build / path).mkdir()
            for path in ("kernel", "loader", *(f"bin/{Path(place).name}" for place in image_report.OWNER)):
                (build / path).write_text("#!/bin/slopsh\n")
                (build / path).chmod(0o755)
            stage10.template(build / "one", build, build / "kernel", build / "loader", None)
            self.assertEqual(sorted(path.name for path in audited),
                             sorted([stage10.INSTALLED.init, *stage10.INSTALLED.programs.split()]))
            audited.clear()
            sha256 = image_contents.digest(build / "template.img")
            stage10.iso(build / "two", build, build / "kernel", build / "loader", None)
            self.assertEqual(sorted(path.name for path in audited),
                             sorted(["init", *stage10.INSTALLER.programs.split()]))
            self.assertEqual(
                (build / "slopinux.iso.disk.report").read_text(),
                (build / "template.img.report").read_text().replace(
                    "image template.img", "image initrd/media/disk.img of slopinux.iso"))
            rows, _ = image_contents.read(build / "slopinux.iso.report")
            self.assertEqual((rows["initrd/media/disk.img"]["CONTENT"],
                              rows["initrd/media/disk.img"]["SOURCE"]),
                             (sha256, "template.img, described in slopinux.iso.disk.report"))
            links = dict(line.split(" ") for line in (build / "media/links").read_text().splitlines())
            self.assertEqual(links, {f"/{path.relative_to(build / 'one/root')}": os.readlink(path)
                                     for path in (build / "one/root").rglob("*") if path.is_symlink()})
            # slopinstall wants /init to lead to a link.
            self.assertEqual(links["/init"], "/etc/slop/first-boot")
            self.assertEqual(links["/etc/slop/first-boot"], "first-boot.sl")
            self.assertEqual(links["/libexec/slopsetup"], f"{stage10.PROFILE}/libexec/slopsetup")
            self.assertEqual(links["/bin/ls"], "slopbox")
            # An installed system adds the repository that the public installer is made from (D-291).
            lock = (stage10.ROOT / "packages/installer.lock").read_text()
            core = (build / "one/root/etc/slop/core-repository").read_text().split()
            self.assertIn(f"\nrepository {core[core.index('--') + 1]} - "
                          f"{core[core.index('--root-sha256') + 1]}\n", lock)
            self.assertTrue((build / "one/root" / core[core.index("--ca") + 1].removeprefix("/")).is_file())
            # Both the installed template and the installer ISO carry the official channel catalog (spam#28).
            for label, root_dir in (("installed", build / "one/root"), ("installer", build / "two/root")):
                catalog_file = root_dir / "etc/spam/channels.toml"
                self.assertTrue(catalog_file.is_file(), f"{label} missing /etc/spam/channels.toml")
                catalog = tomllib.loads(catalog_file.read_text())
                self.assertEqual(catalog["order"], ["core", "extra", "community", "dev"])
                self.assertEqual(catalog["core"]["root_sha256"], core[core.index("--root-sha256") + 1])
                for ch in catalog["order"]:
                    self.assertTrue((root_dir / catalog[ch]["ca"].removeprefix("/")).is_file(),
                                    f"{label} missing CA for {ch}")

            before = (build / "slopinux.iso.report").read_bytes()
            with (build / "template.img").open("ab") as file:
                file.write(b"another disk")
            with self.assertRaisesRegex(SystemExit, "template.img.report is not about"):
                stage10.iso(build / "three", build, build / "kernel", build / "loader", None)
            self.assertEqual((build / "slopinux.iso.report").read_bytes(), before)

    def test_source_replaced(self):
        """Another build may replace a program after it was copied. That adds no text to it."""
        with tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp:
            build = Path(tmp)
            (build / "program").write_text("of a later build")
            (build / "tree").mkdir()
            for name in ("copied", "longer"):
                (build / "tree" / name).write_text(name)
            report = image_report.Report(build)
            report.tree("root", build / "tree",
                        dict.fromkeys(("copied", "longer"), build / "program"), texts={"longer"})
            self.assertEqual({path: row[-1] for path, row in report.rows.items() if path != "root"},
                             {"root/copied": "program",
                              "root/longer": f"program with text of {image_report.STAGE10}"})

    def test_missing_accounts(self):
        """Without one of the account files nobody could log in: no tree is written (D-247)."""
        with tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp:
            work = Path(tmp)
            for name in {stage10.STAGE6.init, *stage10.STAGE6.programs.split()}:
                (work / name).touch()
            tree = work / "root"
            tree.mkdir()
            before = tree.stat()
            for name in ("etc/passwd", "etc/group", "etc/shadow", ""):  # "": all of it
                overlay = work / "overlay"
                shutil.copytree(stage10.ROOT / "config/slop" / stage10.STAGE6.overlay, overlay)
                (shutil.rmtree if not name else os.unlink)(overlay / name)
                with self.subTest(missing=name), self.assertRaises(FileNotFoundError) as caught:
                    stage10.prepare_tree(stage10.STAGE6._replace(overlay=str(overlay)), tree, work)
                self.assertEqual(caught.exception.filename, name or "etc/passwd")
                self.assertEqual(tree.stat(), before)
                shutil.rmtree(overlay, ignore_errors=True)

    def test_stage6_configuration(self):
        """Nothing in the Stage 6 directories is left out of its image."""
        conf = stage10.ROOT / "config/slop"
        self.assertEqual({conf / unit for unit in stage10.STAGE6.units},
                         set((conf / "services-stage6/available").iterdir()))
        for link in (conf / "services-stage6/enabled").iterdir():
            self.assertEqual(os.readlink(link), f"../available/{link.name}")
        self.assertEqual(len(list((conf / "services-stage6/enabled").iterdir())),
                         len(stage10.STAGE6.units))
        self.assertFalse([path for path in (conf / stage10.STAGE6.overlay).rglob("*")
                          if path.is_symlink()])

    def test_stage6_paths(self):
        build = stage10.ROOT / "build"
        with patch.object(stage10, "prepare_tree") as prepare, patch.object(stage10, "ext4"):
            for image, tree in ((build / "x.img", "/"), (build / "x.img", ""),
                                (build / "x.img", build), (build / "x.img", build / "../docs"),
                                ("x.img", build / "x"), (build, build / "x"),
                                (build / "x/..", build / "x"), (build / "x.img", build / "x/..")):
                with self.assertRaisesRegex(SystemExit, "must be under"):
                    stage10.stage6(["bin", str(image), str(tree)])
            for tree in (build / "x", build / "x/../x"):
                with self.assertRaisesRegex(
                        SystemExit, "x is the place of the tree and overlaps .*/x/y/z.img"):
                    stage10.stage6(["bin", str(build / "x/y/z.img"), str(tree)])
            prepare.assert_not_called()

    def test_partitions(self):
        sector = stage10.mbr(256)
        self.assertEqual(len(sector), 512)
        self.assertEqual(sector[510:], b"\x55\xaa")
        self.assertEqual(sector[478:510], bytes(32))
        esp = struct.unpack_from("<B3xII", sector, 450)
        root = struct.unpack_from("<B3xII", sector, 466)
        self.assertEqual(esp, (0xef, 2048, 131072))
        self.assertEqual(root, (0x83, esp[1] + esp[2], 524288))
        self.assertEqual((root[1] + root[2]) * 512, 321 * 1024**2)


unittest.main()
