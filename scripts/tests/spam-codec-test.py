#!/usr/bin/env python3
"""Independent gzip/DEFLATE cross-checks using Python's standard-library zlib.
Only the audited Slopinux probe is executed; every output stays under BUILD.
"""
import gzip
import os
from pathlib import Path
import random
import subprocess
import time
import zlib

root = Path(__file__).resolve().parents[2]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
probe = build / "bin/spam-codec"
reports = build / "reports"
reports.mkdir(parents=True, exist_ok=True)
report = reports / f"spam-codec-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}-{os.getpid()}.txt"
checks = 0


def run(mode, data, ok=True):
    global checks
    result = subprocess.run([probe, mode], input=data, capture_output=True, timeout=10)
    checks += 1
    if (result.returncode == 0) != ok or result.returncode < 0:
        raise AssertionError(f"{mode}: exit {result.returncode}; {result.stderr!r}; input {data[:64].hex()}")
    if not ok and result.stdout:
        raise AssertionError("failed decode emitted partial output")
    return result.stdout


def pack(data, level=6, strategy=zlib.Z_DEFAULT_STRATEGY):
    codec = zlib.compressobj(level, zlib.DEFLATED, 31, 8, strategy)
    return codec.compress(data) + codec.flush()


try:
    rng = random.Random(0x534c504b47)
    corpus = [b"", b"hello\n", bytes(range(256))*300, b"a"*200000,
              b"abcde"*40000, rng.randbytes(150000)]
    for _ in range(120):
        n = rng.randrange(8192)
        alphabet = rng.randrange(1, 257)
        corpus.append(bytes(rng.randrange(alphabet) for _ in range(n)))
    block_types = set()
    for index, plain in enumerate(corpus):
        encoded = run("encode", plain)
        assert gzip.decompress(encoded) == plain, f"Python rejects encoded case {index}"
        assert run("decode", encoded) == plain, f"own round trip {index}"
        assert run("encode", plain) == encoded, f"nondeterministic case {index}"
        for level, strategy in [(0, zlib.Z_DEFAULT_STRATEGY), (6, zlib.Z_DEFAULT_STRATEGY),
                                (9, zlib.Z_FIXED), (6, zlib.Z_HUFFMAN_ONLY), (6, zlib.Z_RLE)]:
            foreign = pack(plain, level, strategy)
            block_types.add((foreign[10] >> 1) & 3)
            assert run("decode", foreign) == plain, f"foreign round trip {index}/{level}/{strategy}"
    assert block_types == {0, 1, 2}, block_types
    # Cross-block history, stored alignment and non-final Huffman blocks.
    codec = zlib.compressobj(6, zlib.DEFLATED, 31)
    parts = [b"abcd"*5000, b"abcd"*10000, rng.randbytes(5000)]
    stream = b"".join(codec.compress(p) + codec.flush(zlib.Z_SYNC_FLUSH) for p in parts)
    stream += codec.flush()
    assert run("decode", stream) == b"".join(parts)
    assert run("decode", pack(b"abc") + pack(b"def")) == b"abcdef"
    # All optional gzip fields, including header CRC; names are inert bytes.
    base = pack(b"optional")
    header = bytearray(base[:10]); header[3] = 31
    header += b"\x05\x00extra../../file\0comment\0"
    header += (zlib.crc32(header) & 65535).to_bytes(2, "little")
    extended = bytes(header) + base[10:]
    assert run("decode", extended) == b"optional"
    for n in range(len(extended)):
        run("decode", extended[:n], False)
    for at in [0, 2, 3, len(header)-1, len(extended)-8, len(extended)-4]:
        bad = bytearray(extended); bad[at] ^= 0x80
        run("decode", bad, False)
    run("decode", pack(b"ok") + b"garbage", False)
    run("decode", pack(b"x" * (2*1024*1024+1)), False)
    # A range of length/distance codes, including distances across the window.
    for distance in [1,2,3,4,5,7,9,17,33,65,129,257,513,1025,2049,4097,8193,16385,32768]:
        prefix = rng.randbytes(distance)
        plain = prefix + prefix + prefix[:258]
        assert run("decode", pack(plain)) == plain
        assert gzip.decompress(run("encode", plain)) == plain
    report.write_text(f"test: spam-codec\nresult: PASS\nchecks: {checks}\n"
                      f"oracle: Python zlib {zlib.ZLIB_RUNTIME_VERSION}\nblock types: stored, fixed, dynamic\n")
    print(f"spam-codec: PASS ({checks} checks); report: {report}")
except Exception as error:
    report.write_text(f"test: spam-codec\nresult: FAIL\nchecks: {checks}\nerror: {error}\n")
    raise
