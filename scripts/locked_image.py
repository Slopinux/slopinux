#!/usr/bin/env python3
"""Build an image from exactly the inputs that its lock file names (D-250).

locked_image.py write IMAGE LOCK REPOSITORY --name NAME --root-sha256 HEX [INPUTS]
  Write LOCK: the newest version of each package of IMAGE in the SPAM repository, and the
  kernel, its modules, the loader, the tools and the files of this repository that are in
  the image or write it, as they are now, with a digest of where packages/base.toml has the
  image's programs in their packages. The image is built once from them and thrown away:
  no lock is written that no image can be built from. Nothing else writes a lock.
locked_image.py build IMAGE LOCK REPOSITORY --out DIR [INPUTS]
  Install the locked versions into an empty SPAM state, compare all inputs with LOCK and
  write the image and its report (D-251), for the installer also that of its template of the
  disk, to DIR. Any difference stops the build and leaves DIR as it was.
locked_image.py check IMAGE LOCK
  Compare LOCK with the tools and with the files of this repository as they are now.

IMAGE       stage6, disk, installer (D-284) or live
REPOSITORY  its directory or URL. NAME and HEX say which repository it must be, HEX being
            the SHA-256 of its root metadata. Both are in the lock.
INPUTS      --spam PROGRAM, --ca FILE for an https:// repository, and for all but stage6
            --kernel FILE, --loader FILE; for live also --modules DIR (kernel-module.py), and
            for the installer --metadata FILE.tar, which `admin.py medium` of Slopinux/spam-tools
            makes: the signed metadata of core, valid for as long as the installer can be used
"""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from typing import NamedTuple
import zlib

import base_packages
import file_set
import image_report
from image_report import Profile, Report, digest
import stage10

ROOT = stage10.ROOT


class Locked(NamedTuple):
    file: str        # the name of the finished image
    root: stage10.Image  # its root filesystem
    programs: str    # all programs in it, which decide its packages
    tools: str       # the programs of the host that write its bytes
    base: str = ""   # a package without programs that its signed copy of the repository installs


def programs(image):
    return f"{image.init} {image.programs} {image.scripts}"


IMAGES = {
    "stage6": Locked("stage6-root.img", stage10.STAGE6, programs(stage10.STAGE6), "mke2fs"),
    "disk": Locked("slopinux.img", stage10.DISK, programs(stage10.DISK),
                   "mke2fs mkfs.fat mcopy"),
    "installer": Locked("slopinux.iso", stage10.INSTALLER,
                        programs(stage10.INSTALLER) + " " + programs(stage10.INSTALLED),
                        "mke2fs mkfs.fat mcopy xorriso python zlib", "slopbase"),
    "live": Locked("slopinux-live.iso", stage10.LIVE, programs(stage10.LIVE),
                   "mkfs.fat mcopy xorriso python zlib"),
}
# What makes a tool print its version; the first one in the output is taken.
VERSION_OPTIONS = {"mke2fs": ["-V"], "mkfs.fat": [], "mcopy": ["--version"],
                   "xorriso": ["--version"]}
MODULE = re.compile(r"\w[\w-]*\.ko", re.ASCII)  # the file name of a kernel module
METADATA = re.compile(r"repository\.json|metadata/(root|snapshot|targets)/[1-9][0-9]*\.json")


def refuse(message):
    sys.exit(f"locked_image: {message}")


# ---------------------------------------------------------------------------
# The lock file: one line "KIND NAME VERSION SHA256" for each input, sorted, "-" for a
# version or sum that an input does not have. In the program: {"KIND NAME": "VERSION SHA256"}.

def render(image, inputs):
    return (f"# Every input of the image {image} (D-250): KIND NAME VERSION SHA256.\n"
            "# Written by scripts/locked_image.py, never by hand.\n"
            + "".join(f"{key} {value}\n" for key, value in sorted(inputs.items())))


def read(path, image):
    try:
        text = path.read_text()
    except (OSError, UnicodeDecodeError) as error:
        refuse(f"cannot read the lock {path}: {error}")
    inputs = {}
    wrong = f"{path} is not a lock of the image {image} as this program writes it"
    for number, line in enumerate(text.splitlines(), 1):
        if not line.startswith("#"):
            fields = line.split()
            if len(fields) != 4 or line != " ".join(fields):
                refuse(f"{wrong}: line {number} is not KIND NAME VERSION SHA256: {line!r}")
            inputs[" ".join(fields[:2])] = " ".join(fields[2:])
    if render(image, inputs) != text:
        refuse(wrong)
    return inputs


def compare(lock, locked, found, result="no image was built"):
    different = [f"  {key}: locked {locked.get(key, 'nothing')}, found {found.get(key, 'nothing')}"
                 for key in sorted(locked.keys() | found.keys())
                 if locked.get(key) != found.get(key)]
    if different:
        refuse("\n".join([f"the inputs are not those of {lock}; {result}", *different]))


# ---------------------------------------------------------------------------
# The inputs. Files are copied first and the copies compared and used, so that a file
# changed during the build cannot slip in.

def output(*command):
    """The standard output of a command, which must succeed."""
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True)
    if result.returncode:
        refuse(f"{Path(command[0]).name} {command[1]}: {result.stderr.strip()}")
    return result.stdout


def copy(source, destination, what):
    """Copy a file and return the SHA-256 of the copy."""
    if source is None:
        refuse(f"this image needs {what}")
    try:
        shutil.copyfile(source, destination)
    except OSError as error:
        refuse(f"{what}: {error.strerror}: {source}")
    return digest(destination)


def boot_files(options, stage):
    """The loader, and the kernel with the files that say what its licence and source are, if it has
    them. stage10.py makes the texts beside it from these."""
    place = stage / "kernel"
    place.mkdir()
    kernel = copy(options.kernel, place / "vmlinuz", "--kernel")
    version = output(sys.executable, ROOT / "scripts/kernel-version.py",
                     place / "vmlinuz").split()[0]
    found = {f"kernel {name}": f"- {copy(options.kernel.with_name(name), place / name, '--kernel')}"
             for name in stage10.NOTICES if options.kernel.with_name(name).exists()}
    return found | {"kernel vmlinuz": f"{version} {kernel}",
                    "loader BOOTX64.EFI": f"- {copy(options.loader, stage / 'BOOTX64.EFI', '--loader')}"}


def modules(options, stage):
    """The kernel modules. The list is read once, and checked before a module is copied."""
    target = stage / "kmods-gpu"
    target.mkdir()
    source = options.modules and options.modules / "load-order"
    found = {"module load-order": f"- {copy(source, target / 'load-order', '--modules')}"}
    names = (target / "load-order").read_text(errors="replace").splitlines()
    for name, times in Counter(names).items():
        if not MODULE.fullmatch(name):
            refuse(f"{source}: not the file name of a module: {name!r}")
        if times > 1:
            refuse(f"{source}: {name} is there {times} times")
    return found | {f"module {name}": f"- {copy(options.modules / name, target / name, '--modules')}"
                    for name in names}


def tools(names):
    found = {}
    for name in names:
        if name == "python":
            version = sys.version.split()[0]
        elif name == "zlib":
            version = zlib.ZLIB_RUNTIME_VERSION
        elif shutil.which(name) is None:
            refuse(f"missing tool: {name}")
        else:
            result = subprocess.run([name, *VERSION_OPTIONS[name]], text=True,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            match = re.search(r"\d+(\.\w+)+", result.stdout)
            if match is None:
                refuse(f"{name} does not say its version: {result.stdout.strip()}")
            version = match[0]
        found[f"tool {name}"] = f"{version} -"
    return found


def mke2fs_config(stage):
    """The features of a new filesystem. mke2fs reads the copy from now on. Without a file it
    takes defaults of its own, and so it does without a copy."""
    config = Path(os.environ.get("MKE2FS_CONFIG") or "/etc/mke2fs.conf")
    copied = stage / "mke2fs.conf"
    found = copy(config, copied, "MKE2FS_CONFIG") if config.exists() else "-"
    os.environ["MKE2FS_CONFIG"] = str(copied)
    return {"tool mke2fs.conf": f"- {found}"}


def scripts():
    """What writes the image and the report about it: this program, the ones it imports, what
    stage10.py runs, and the audit, which image_report.py loads by its path."""
    loaded = [Path(module.__file__).resolve() for module in list(sys.modules.values())
              if getattr(module, "__file__", None)]
    return [ROOT / "scripts/make-disk-image.sh", ROOT / "scripts/elf-audit.py",
            *(path for path in loaded if path.parent == ROOT / "scripts")]


def repository_files(image, checkout):
    """The configuration and the scripts come from the checkout, where anybody may change them at
    any time. The scripts decide modes, links and accounts. stage10.py uses the copies."""
    found = {}
    roots = [IMAGES[image].root, *([stage10.INSTALLED] if image == "installer" else [])]
    for source in [*(file for root in roots for file in stage10.configuration(root).values()),
                   *(stage10.licences().values() if image != "stage6" else ()), *scripts()]:
        name = source.relative_to(ROOT)
        copied = checkout / name
        copied.parent.mkdir(parents=True, exist_ok=True)
        found[f"file {name}"] = f"- {copy(source, copied, 'a file of the image')}"
        copied.chmod(0o755)  # make-disk-image.sh is run
    stage10.ROOT = image_report.ROOT = checkout  # also for their names in the report
    return found


def places(image):
    """[(place, package)] of the image's programs, from packages/base.toml."""
    names = IMAGES[image].programs.split()
    found = sorted((place, package) for package, definition in base_packages.EVERY.items()
                   for place in definition["programs"] if Path(place).name in names)
    # stage10.py takes the last place in the file, which the digest below would not show.
    twice = [name for name, count in Counter(Path(place).name for place, _ in found).items()
             if count > 1]
    if twice:
        refuse(f"packages/base.toml has more than one place for {', '.join(twice)}")
    return found


def places_digest(image):
    """Another place of a program can be another file of the same archives. The rest of
    packages/base.toml, such as the version for the next release, is not in the image."""
    text = "".join(f"{place} {package}\n" for place, package in places(image))
    return {"places packages/base.toml": f"- {hashlib.sha256(text.encode()).hexdigest()}"}


def packages(image):
    return sorted({package for _, package in places(image)} | set(IMAGES[image].base.split()))


def add(spam, state, name, repository, root, *more):
    output(spam, "repo", "add", name, repository, "--root-sha256", root, *more, "--root", state)


def exactly(spam, state, wanted, versions):
    """Install these versions, with the file `wanted`; the packages of SPAM's lock of them."""
    wanted.write_text("# spam export 1\n" + "".join(
        f"{package}@{version}\n" for package, version in sorted(versions.items())))
    output(spam, "import", wanted, "--root", state)
    return json.loads(output(spam, "lock", "--dry-run", "--json", "--root", state))["packages"]


def metadata(options, stage, name):
    """Unpack the metadata for a medium into stage/media/NAME, the copy of the repository."""
    if name != "core":
        refuse(f"the installer installs from core, not from {name}")
    top = stage / "media" / name
    top.mkdir(parents=True)
    file = stage / "metadata.tar"
    found = {"metadata medium.tar": f"- {copy(options.metadata, file, '--metadata')}"}
    try:
        with tarfile.open(file, "r:") as archive:
            for member in archive:
                if not member.isreg() or not METADATA.fullmatch(member.name):
                    refuse(f"{options.metadata}: not a file of a medium's metadata: {member.name!r}")
                target = top / member.name
                target.parent.mkdir(parents=True, exist_ok=True)
                with target.open("xb") as out:
                    shutil.copyfileobj(archive.extractfile(member), out)
    except (tarfile.TarError, OSError) as error:
        refuse(f"{options.metadata}: {error}")
    return found


def media(options, stage, repository, versions):
    """The rest of stage/media, what slopinstall installs from: the packages of the disk and the
    lock of them. SPAM makes that lock from this copy of the repository, so it has checked all of
    it: signatures, dates and archives."""
    name, root = repository
    top = stage / "media"
    (top / name / "packages").mkdir()
    base = {package for _, package in places("installer")
            if package in base_packages.PACKAGES["slopbase"]["runtime"]} | {"slopbase"}
    for package in json.loads(output(options.spam, "lock", "--dry-run", "--json", "--root",
                                     stage / "state"))["packages"]:
        if package["name"] in base:
            archive = f"{package['archive']}.slpkg"  # which SPAM has checked and kept
            shutil.copyfile(stage / "state/cache" / archive, top / name / "packages" / archive)
    state = stage / "media-state"
    add(options.spam, state, name, top / name, root)
    exactly(options.spam, state, stage / "media-packages",
            {package: versions[package] for package in base})
    output(options.spam, "lock", "--root", state)
    shutil.copyfile(state / "profiles/default/lock.json", top / "base.lock.json")
    (top / f"{name}.sha256").write_text(f"{root}\n")
    # What slopinstall asks for, when the disk is written already. Above each package was named, but
    # here all of them have to come with slopbase, or SPAM refuses.
    state = stage / "media-install"
    add(options.spam, state, name, top / name, root)
    output(options.spam, "install", "slopbase", "--locked-from", top / "base.lock.json",
           "--root", state)


def install(image, options, stage, repository, versions):
    """Install the packages of the image into an empty state, in `versions` or, without
    them, the newest. SPAM checks the signatures from the root metadata on."""
    state = stage / "state"
    name, root = repository
    found = metadata(options, stage, name) if image == "installer" else {}
    add(options.spam, state, name, options.repository, root,
        *(["--ca", options.ca] if options.ca else []))
    if versions is None:
        versions = {package: json.loads(output(options.spam, "info", package, "--json",
                                               "--root", state))["version"]
                    for package in packages(image)}
    installed = exactly(options.spam, state, stage / "packages", versions)
    more = Counter(package["name"] for package in installed) - Counter(list(versions))
    if more:
        refuse(f"{', '.join(sorted(more))}: installed as a dependency, but not a package of "
               f"the image {image} or a second version of one")
    for place, package in places(image):
        owners = json.loads(output(options.spam, "owns", place, "--json", "--root", state))
        if owners != [package]:
            refuse(f"{place} is from the package {' and '.join(owners)}, but packages/base.toml "
                   f"has it in {package}")
    if image == "installer":
        media(options, stage, repository, versions)
    return found | {f"repository {name}": f"- {root}"} | {
        f"package {package['name']}": f"{package['version']} {package['archive']}"
        for package in installed}


def here(image, stage):
    """The inputs that no argument names: the tools and what comes from the checkout."""
    names = IMAGES[image].tools.split()
    return (tools(names) | (mke2fs_config(stage) if "mke2fs" in names else {})
            | repository_files(image, stage.parent) | places_digest(image))


def gather(image, options, stage, repository, versions=None):
    found = here(image, stage)
    if image != "stage6":  # which is only a root filesystem, without a kernel
        found |= boot_files(options, stage)
    if image == "live":
        found |= modules(options, stage)
    return found | install(image, options, stage, repository, versions)


def finish(options, stage):
    """Make the image and its reports in `stage` from what gather() left there."""
    image, file = options.image, IMAGES[options.image].file
    # `stage` has no bin directory, so a program can only come from the profile.
    profile = Profile(options.spam, stage / "state")
    try:
        if image == "stage6":
            tree, report = stage / "root", Report(stage, profile)
            stage10.report_root(report, tree, stage10.prepare_tree(
                stage10.STAGE6, tree, profile.tree, installed=True))
            stage10.ext4(tree, stage / file, stage / "ext4-work")
            report.write(stage / file, file)
        else:
            makers = {"disk": [stage10.disk], "installer": [stage10.template, stage10.iso],
                      "live": [stage10.live_iso]}[image]
            for make in makers:
                work = stage / make.__name__
                work.mkdir()
                make(work, stage, stage / "kernel/vmlinuz", stage / "BOOTX64.EFI", profile)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        refuse(f"no image was built: {error}")


# ---------------------------------------------------------------------------

def write(options, stage):
    found = gather(options.image, options, stage, (options.name, options.root_sha256))
    finish(options, stage)
    options.lock.write_text(render(options.image, found))
    print(f"locked_image: wrote {options.lock} ({len(found)} inputs)")


def build(options, stage):
    image, file = options.image, IMAGES[options.image].file
    locked = read(options.lock, image)
    missing = [name for name in packages(image) if f"package {name}" not in locked]
    if missing:
        refuse(f"{options.lock} has no package {', '.join(missing)}")
    repositories = [(key.split()[1], value.split()[1]) for key, value in locked.items()
                    if key.startswith("repository ")]
    if len(repositories) != 1:
        refuse(f"{options.lock} must name one repository")
    versions = {name: locked[f"package {name}"].split()[0] for name in packages(image)}
    compare(options.lock, locked, gather(image, options, stage, repositories[0], versions))
    finish(options, stage)
    # The tools alone are not copied, so one may have been replaced since.
    names = IMAGES[image].tools.split()
    compare(options.lock, {f"tool {name}": locked[f"tool {name}"] for name in names}, tools(names))
    more = [stage10.INSTALLED_REPORT] if image == "installer" else []
    with file_set.alone():
        file_set.publish([stage / name for name in (file, f"{file}.report", *more)], options.out,
                         stage / "old")
    print(f"locked_image: built {options.out / file} from {options.lock}")


def check(options, stage):
    locked = read(options.lock, options.image)
    compare(options.lock, {key: value for key, value in locked.items()
                           if key.split()[0] in ("tool", "file", "places")},
            here(options.image, stage), "they changed after it was written")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("write", "build", "check"):
        command = commands.add_parser(name)
        command.add_argument("image", choices=IMAGES)
        command.add_argument("lock", type=Path)
        if name == "check":
            continue
        command.add_argument("repository")
        command.add_argument("--spam", type=Path, required=True)
        for option in ("--ca", "--kernel", "--loader", "--modules", "--metadata"):
            command.add_argument(option, type=Path)
        if name == "write":
            command.add_argument("--name", required=True)
            command.add_argument("--root-sha256", required=True)
        else:
            command.add_argument("--out", type=Path, required=True)
    options = parser.parse_args()
    for name, value in vars(options).items():
        if isinstance(value, Path):
            setattr(options, name, value.resolve())
    if options.command != "check" and "://" not in options.repository:
        options.repository = str(Path(options.repository).resolve())
    file_set.end_on_signals()
    os.umask(0o022)
    os.chdir(ROOT)
    (ROOT / "build").mkdir(exist_ok=True)
    # Next to the result, so that the finished image is only renamed.
    parent = options.out if options.command == "build" else ROOT / "build"
    if ROOT / "build" not in (parent, *parent.parents):
        refuse(f"--out must be below {ROOT / 'build'}")
    parent.mkdir(parents=True, exist_ok=True)
    # Laid out as a checkout: beside the copies of its files the work is in build/, because
    # make-disk-image.sh writes nowhere else.
    with tempfile.TemporaryDirectory(dir=parent, prefix="locked-") as checkout:
        os.environ["HOME"] = checkout  # for spam
        stage = Path(checkout, "build")
        stage.mkdir()
        {"write": write, "build": build, "check": check}[options.command](options, stage)


if __name__ == "__main__":
    main()
