"""Verify the root trees of the images and the disk contract shared by firmware, Linux and
the installer."""
import contextlib
import hashlib
import itertools
import os
from pathlib import Path
import shutil
import stat
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import file_set
import image_report
import mkcpio
import release
import stage10


def without_tools(*command):
    """In place of stage10.run: only makes the file that the command would write."""
    if command[0] in ("env", "xorriso"):
        Path(command[-1 if "-extract" in command else -2]).touch()


def disk_report(build):
    """Write an empty slopinux.img and a report about it."""
    (build / "slopinux.img").touch()
    text = image_report.HEADER.format(name="slopinux.img", digest=hashlib.sha256().hexdigest())
    (build / "slopinux.img.report").write_text(text)
    return text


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
            for name in ("sloplog.conf", "services-vga/available/logger.conf",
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
                             {"logger.conf", "shell.conf", "welcome.conf"})
            self.assertIn("tty = tty1", (enabled / "shell.conf").read_text())
            self.assertIn("arg = /bin/live-session", (enabled / "shell.conf").read_text())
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

    def test_root_tree(self):
        build = stage10.ROOT / "build"
        build.mkdir(exist_ok=True)
        commands = [name for name, package in release.BASE_COMMANDS.items()
                    if package == "slopbox" and name != "slopbox"]
        for mask, builder in ((0o077, 0o022), (0o002, 0o022), (0o022, 0o077), (0o022, 0o002)):
            with self.subTest(source=oct(mask), builder=oct(builder)), tempfile.TemporaryDirectory(dir=build) as tmp:
                work = Path(tmp)
                previous = os.umask(mask)
                try:
                    binaries = work / "bin"
                    binaries.mkdir()
                    for name in ("slopinit slopctl sloplogd sloplog slopbox slopsh getty login "
                                 "passwd slopuser slopnet spam slopsetup").split():
                        (binaries / name).touch(mode=0o777)
                    conf = work / "config/slop"
                    units = conf / "services-stage6/available"
                    units.mkdir(parents=True)
                    for path in (conf / "sloplog.conf", units / "logger.conf", units / "getty.conf"):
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
                    program = name == "init" or name.startswith("bin/")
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
            return {"init", *(f"bin/{name}" for name in image.programs.split())}

        for make, programs in ((stage10.disk, expected(stage10.DISK)), (stage10.iso, {"init"}),
                               (stage10.live_iso, expected(stage10.LIVE))):
            with self.subTest(medium=make.__name__), \
                    tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp:
                build, work = Path(tmp), Path(tmp, "work")
                for path in (build / "bin", build / "kmods-gpu", work):
                    path.mkdir()
                disk_report(build)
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
        """The installer gets a report of the disk in it, which must be about that disk (D-251)."""
        with tempfile.TemporaryDirectory(dir=stage10.ROOT / "build") as tmp, \
                patch.object(stage10, "run", without_tools), \
                patch.object(image_report, "audit", lambda path: "-"):
            build = Path(tmp)
            (build / "bin").mkdir()
            for path in ("bin/slopinstall", "kernel", "loader"):
                (build / path).touch()
            text = disk_report(build)

            def iso(name):
                (build / name).mkdir()
                stage10.iso(build / name, build, build / "kernel", build / "loader")

            (build / "slopinux.img").write_text("another disk")
            with self.assertRaisesRegex(SystemExit, "slopinux.img.report is not about"):
                iso("refused")
            self.assertEqual(list(build.glob("*.iso*")), [])
            (build / "slopinux.img").write_text("")
            iso("work")
            self.assertEqual((build / "slopinux.iso.disk.report").read_text(), text.replace(
                "image slopinux.img", "image initrd/disk.img of slopinux.iso"))
            row = next(line.split("\t") for line in (build / "slopinux.iso.report").read_text()
                       .splitlines() if line.startswith("initrd/disk.img\t"))
            self.assertEqual((row[3], row[-1]), (hashlib.sha256().hexdigest(),
                             "slopinux.img, described in slopinux.iso.disk.report"))

            # Other builds replace the disk and its report, before the installer's build gets the
            # lock and after it read them: it has the disk that both reports are about.
            def replace(text):
                (build / "slopinux.img").write_text(text)
                sha256 = hashlib.sha256(text.encode()).hexdigest()
                (build / "slopinux.img.report").write_text(
                    image_report.HEADER.format(name="slopinux.img", digest=sha256))
                return sha256

            alone, collect = file_set.alone, mkcpio.collect

            @contextlib.contextmanager
            def waited():
                with alone():
                    replace("before")
                    yield

            def later(*arguments):
                replace("after")
                return collect(*arguments)

            sha256 = replace("before")
            replace("first")
            with patch.object(file_set, "alone", waited), patch.object(mkcpio, "collect", later):
                iso("replaced")
            entries = {name: data for name, *_, data in
                       mkcpio.iter_archive(build / "replaced/initrd")}
            self.assertEqual(entries["disk.img"], b"before")
            self.assertIn(f"\n# image SHA-256: {sha256}\n",
                          (build / "slopinux.iso.disk.report").read_text())
            self.assertIn(f"\ninitrd/disk.img\tfile\t0400\t{sha256}\t",
                          (build / "slopinux.iso.report").read_text())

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
