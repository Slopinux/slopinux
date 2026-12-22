"""Use a private working directory as SlopFiles' root even on long build paths."""
from pathlib import Path
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(dir=binary.parent) as tmp:
    root = Path(tmp)
    for folder in ("z", "b/child", "many", "search/child"):
        (root / folder).mkdir(parents=True)
    # The unprivileged runner owns the fixture. Give it the same search-only
    # access as a non-owner of a 0711 directory.
    (root / "search").chmod(0o111)
    (root / "a").write_bytes(b"abc")
    (root / "link").symlink_to("b")
    for length in (61, 62):
        (root / "z" / ("x" * length)).mkdir()
    for i in range(512):
        (root / "many" / str(i)).touch()
    subprocess.run([binary, "--files"], cwd=root, check=True)
