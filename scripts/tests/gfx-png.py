"""PNG and RFC 1950/1951 fixtures for the audited slopgfx host test."""
import random
import struct
import subprocess
import sys
import zlib


def check(name, data, expected=None, size=None):
    mode = "--png" if size is None else "--inflate"
    payload = struct.pack("<II", len(data), size or 0) + data
    result = subprocess.run([sys.argv[1], mode], input=payload, stdout=subprocess.PIPE,
                            timeout=10)
    if result.returncode != int(expected is None) or result.stdout != (expected or b""):
        raise SystemExit(f"{name}: unexpected status {result.returncode} or output "
                         f"{result.stdout[:24]!r}")


def chunk(tag, data=b""):
    return (struct.pack(">I", len(data)) + tag + data +
            struct.pack(">I", zlib.crc32(tag + data)))


def header(kind=0, width=1, height=1, depth=8, compression=0, filtering=0, interlace=0):
    return chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, kind,
                                      compression, filtering, interlace))


def idat(raw):
    return chunk(b"IDAT", zlib.compress(raw))


signature = b"\x89PNG\r\n\x1a\n"
end = chunk(b"IEND")
blue = b"\0\0\xff"


def transparency():
    cases = [
        ("reserved bit", 0, chunk(b"abcd"), b"\x07", b"\x07"*3),
        ("gray key", 0, chunk(b"tRNS", b"\0\x07"), b"\x07\x08", blue+b"\x08"*3),
        ("gray high bits", 0, chunk(b"tRNS", b"\xff\x07"), b"\x07", blue),
        ("RGB key", 2, chunk(b"tRNS", b"\0r\0g\0b"), b"rgbrga", blue+b"rga"),
        ("RGB high bits", 2, chunk(b"tRNS", b"\x01r\x02g\x03b"), b"rgb", blue),
        ("gray alpha", 4, b"", b"\xff\x80", b"\x80\x80\xff"),
        ("RGBA", 6, b"", b"\xff\0\0\x80", b"\x80\0\x7f"),
    ]
    for name, kind, extra, pixels, expected in cases:
        image = header(kind, len(expected)//3) + extra + idat(b"\0"+pixels)
        check(name, signature + image + end, expected)
    # At (1,1) the predictor is 6+14-10 = 10, exactly the upper-left pixel.
    image = header(width=2, height=2) + idat(bytes([0, 10, 14, 4, 252, 67]))
    check("Paeth upper left", signature + image + end,
          b"".join(bytes([v])*3 for v in (10, 14, 6, 77)))
    return len(cases)+1


def invalid_png():
    gray = header()
    rgb = header(2)
    indexed = header(3)
    palette = chunk(b"PLTE", b"rgb")
    key = chunk(b"tRNS", b"\0\0")
    rgb_key = chunk(b"tRNS", b"\0"*6)
    pixel = idat(b"\0\0")
    color = idat(b"\0rgb")
    extra = chunk(b"tEXt", b"key\0value")
    stream = zlib.compress(b"\0\0")
    cases = {
        "first chunk": extra + gray + pixel,
        "duplicate IHDR": gray + gray + pixel,
        "long IHDR": chunk(b"IHDR", gray[8:-4]+b"\0") + pixel,
        "depth": header(depth=4) + pixel,
        "compression": header(compression=1) + pixel,
        "filter method": header(filtering=1) + pixel,
        "interlaced": header(interlace=1) + pixel,
        "zero width": header(width=0) + idat(b"\0"),
        "zero height": header(height=0) + idat(b""),
        "pixel limit": header(width=4097, height=4096) + pixel,
        "pixel limit with complete rows": header(width=4097, height=4096) +
                                          idat(bytes(4098)*4096),
        "reserved color type": header(1) + pixel,
        "unknown color type": header(7) + pixel,
        "nonletter low": gray + chunk(b"a@CD") + pixel,
        "nonletter high": gray + chunk(b"a[CD") + pixel,
        "unknown critical": gray + chunk(b"ABCD") + pixel,
        "reserved critical": gray + chunk(b"ABcD") + pixel,
        "missing IDAT": gray,
        "nonconsecutive IDAT": gray + chunk(b"IDAT", stream[:2]) + extra +
                               chunk(b"IDAT", stream[2:]),
        "missing palette": indexed + pixel,
        "late palette": rgb + color + palette,
        "duplicate palette": rgb + palette*2 + color,
        "palette after key": rgb + rgb_key + palette + color,
        "gray palette": gray + palette + pixel,
        "gray alpha palette": header(4) + palette + idat(b"\0xx"),
        "empty palette": rgb + chunk(b"PLTE") + color,
        "partial entry": rgb + chunk(b"PLTE", b"ab") + color,
        "palette limit": rgb + chunk(b"PLTE", b"abc"*257) + color,
        "palette index": indexed + palette + idat(b"\0\1"),
        "late transparency": gray + pixel + key,
        "duplicate transparency": gray + key*2 + pixel,
        "alpha and key": header(4) + chunk(b"tRNS", b"\0"*4) + idat(b"\0xx"),
        "empty transparency": indexed + palette + chunk(b"tRNS") + pixel,
        "too many alpha values": indexed + palette + key + pixel,
        "wrong key length": rgb + key + color,
        "row filter": gray + idat(b"\5\0"),
        "short scanline": gray + idat(b"\0"),
        "long scanline": gray + idat(b"\0xx"),
        "bad Adler": gray + chunk(b"IDAT", stream[:-1]+b"\0"),
        "bad CRC": gray + pixel[:-1] + bytes([pixel[-1] ^ 1]),
    }
    for name, body in cases.items():
        check(name, signature + body + end)
    check("missing IEND", signature + gray + pixel)
    check("nonempty IEND", signature + gray + pixel + chunk(b"IEND", b"x"))
    check("trailing bytes", signature + gray + pixel + end + b"x")
    return len(cases)+3


def pack_bits(bits):
    """Bits in wire order: first bit occupies the low bit of the first byte."""
    return int(bits[::-1], 2).to_bytes((len(bits)+7)//8, "little")


def wrap(block, raw, cmf=0x78, flags=0):
    flags += -(256*cmf+flags) % 31
    return bytes([cmf, flags]) + block + struct.pack(">I", zlib.adler32(raw))


def invalid_streams():
    # Fixed codes are sent most significant bit first (RFC 1951 §3.2.6).
    literal = "01110001"  # A
    eob = "0000000"
    match = "0000001"    # length 3

    def fixed(bits, raw, cmf=0x78):
        return wrap(pack_bits("110" + bits + eob), raw, cmf)

    # Dynamic block, one distance code. Meta alphabet in canonical order:
    # 0, 1, 16, 18. Two runs of 138 and 118 zeros precede EOB.
    def prefix(hlit=0, hdist=0):
        return "101" + f"{hlit:05b}"[::-1] + f"{hdist:05b}"[::-1] + "0111"

    meta = "010000010010" + "000"*13 + "010"
    # Replace symbol 16 with 2 to describe incomplete two-bit trees.
    meta_two = "000000010010" + "000"*11 + "010000010"
    zeros = "11"+"1111111" + "11"+"1101011"
    lengths = zeros + "01" + "00"

    def dynamic(codes, alphabet=meta, start=prefix()):
        return wrap(pack_bits(start + alphabet + codes), b"")

    empty = b"\x03\0"
    stored = b"\x00\0\0\xff\xff"
    check("dynamic EOB only", dynamic(lengths+"0"), b"", 0)
    check("block limit", wrap(stored*65535 + empty, b""), b"", 0)
    check("overlapping match", fixed(literal+match+"00000", b"AAAA"), b"AAAA", 4)
    cases = {
        "short wrapper": (b"\x78\x01\0\0\0\0\1", 0),
        "method": (wrap(empty, b"", 0x77), 0),
        "window code": (wrap(empty, b"", 0x88), 0),
        "dictionary flag": (wrap(empty, b"", flags=32), 0),
        "header check": (b"\x78\0" + wrap(empty, b"")[2:], 0),
        "Adler A": (wrap(empty, b"")[:-1]+b"\0", 0),
        "Adler B": (wrap(empty, b"")[:-4]+b"\0\1\0\1", 0),
        "extra input": (wrap(empty+b"\0", b""), 0),
        "short output": (wrap(empty, b"\0"), 1),
        "reserved block": (wrap(b"\7\0", b""), 0),
        "too many blocks": (wrap(stored*65536 + empty, b""), 0),
        "stored complement": (wrap(b"\1\0\0\0\0", b""), 0),
        "stored data truncated": (wrap(b"\1\1\0\xfe\xff", b"A"), 1),
        "missing stored data": (wrap(b"\1\xff\xff\0\0", b""), 65535),
        "stored output": (wrap(b"\1\1\0\xfe\xffA", b"A"), 0),
        "literal output": (fixed(literal, b"A"), 0),
        "match output": (fixed(literal+match+"00000", b"AAAA"), 3),
        "distance before start": (fixed(match+"00000", b"\0"*3), 3),
        "distance beyond window": (fixed(literal*257+match+"10000"+"0"*7,
                                         b"A"*260, 8), 260),
        "reserved length": (fixed("11000110", b""), 1),
        "reserved distance": (fixed(literal+match+"11110", b"A"), 4),
        "truncated symbol": (wrap(pack_bits("110"+literal), b"A"), 1),
        "truncated trees": (wrap(b"\5\0", b""), 0),
        "HLIT": (dynamic(lengths+"00"*30+"0", start=prefix(30)), 0),
        "oversubscribed meta": (dynamic("", "001"*18), 0),
        "incomplete meta": (dynamic("", "010"*2+"000"*16), 0),
        "repeat without prior length": (dynamic("1000"), 0),
        "repeat beyond alphabet": (dynamic(zeros+"1000"), 0),
        "repeat beyond alphabet after EOB": (dynamic(zeros+"01"+"1000"+"0"), 0),
        "missing EOB": (dynamic(zeros+"00000"), 0),
        "incomplete literal tree": (dynamic(zeros+"100000", meta_two), 0),
        "incomplete distance tree": (dynamic(zeros+"01100", meta_two), 0),
        "oversubscribed distance tree": (dynamic(zeros+"01"*4+"0", start=prefix(0, 2)), 0),
        "unused single-symbol code": (dynamic(lengths+"1"), 0),
    }
    for name, (stream, size) in cases.items():
        check(name, stream, size=size)
    return len(cases)+3


def interoperability():
    rng = random.Random(354)
    strategies = (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED, zlib.Z_FILTERED,
                  zlib.Z_RLE, zlib.Z_HUFFMAN_ONLY)
    for i in range(500):
        n = rng.randrange(1, 32769)
        period = rng.choice((1, 17, 256, 4096, n))
        raw = (rng.randbytes(period) * ((n+period-1)//period))[:n]
        encoder = zlib.compressobj(i % 10, wbits=9+i%7, strategy=strategies[i//10 % 5])
        stream = encoder.compress(raw) + encoder.flush()
        check(f"zlib {i}", stream, raw, n)
        check(f"short buffer {i}", stream, size=n-1)


if __name__ == "__main__":
    fixtures = transparency() + invalid_png() + invalid_streams()
    interoperability()
    print(f"gfx-png: PASS ({fixtures} fixtures, 500 zlib streams and 500 short buffers)")
