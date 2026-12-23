"""Exercise the real Make target with two local loader revisions, offline."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


env = {k: v for k, v in os.environ.items()
       if not k.startswith("GIT_") and k not in
       ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "GNUMAKEFLAGS", "MAKEFILES", "BUILD")}
env.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull,
           GIT_AUTHOR_NAME="Test", GIT_AUTHOR_EMAIL="test@example.invalid",
           GIT_COMMITTER_NAME="Test", GIT_COMMITTER_EMAIL="test@example.invalid")


def git(repo, *args):
    return subprocess.check_output(["git", *args], cwd=repo, env=env, text=True).strip()


def check(allowed, *args, override_env=""):
    marker = loader / "built"
    marker.unlink(missing_ok=True)
    result = subprocess.run(["make", "-j1", "slopboot", *args], cwd=root,
                            env=dict(env, ALLOW_UNPINNED_SLOPBOOT=override_env),
                            text=True, capture_output=True)
    if ((result.returncode == 0) != allowed or marker.exists() != allowed or
            (not allowed and "git submodule update --init -- slopboot" not in result.stderr)):
        raise SystemExit(f"expected allowed={allowed}, got {result.returncode}, "
                         f"built={marker.exists()}\n{result.stdout}{result.stderr}")


build = Path(sys.argv[1])
build.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(dir=build) as tmp:
    root = Path(tmp)
    loader = root / "slopboot"
    shutil.copy("Makefile", root)
    (root / "scripts").mkdir()
    shutil.copy("scripts/toolchain.mk", root / "scripts")
    for path in [*Path().glob("*/vars.mk"), *Path().glob("*/rules.mk")]:
        (root / path.parent).mkdir(exist_ok=True)
        shutil.copy(path, root / path)
    git(root, "init", "-q")
    git(root, "init", "-q", "slopboot")
    (loader / "Makefile").write_text("check:\n\t@touch built\n")
    git(loader, "add", "Makefile")
    git(loader, "commit", "-qm", "old")
    git(loader, "commit", "--allow-empty", "-qm", "pinned")
    pin = git(loader, "rev-parse", "HEAD")
    git(root, "update-index", "--add", "--cacheinfo", f"160000,{pin},slopboot")
    git(root, "commit", "-qm", "record gitlink")
    check(True)
    git(loader, "checkout", "-q", "--detach", "HEAD^")
    check(False)
    # Staging a gitlink change must not override the committed pin.
    git(root, "add", "slopboot")
    check(False)
    check(False, override_env="1")
    check(False, "ALLOW_UNPINNED_SLOPBOOT=yes")
    check(True, "ALLOW_UNPINNED_SLOPBOOT=1")
    (loader / ".git").rename(root / "loader-git")
    check(False)
    (root / ".git").rename(root / "parent-git")
    check(False)
    check(True, "ALLOW_UNPINNED_SLOPBOOT=1")
    (loader / "Makefile").unlink()
    check(False, "ALLOW_UNPINNED_SLOPBOOT=1")
print("SlopBoot revision: 10 checks passed")
