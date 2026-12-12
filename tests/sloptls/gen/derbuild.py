"""A small DER writer for the sloptls test generators (build-time tool, D-115).

Written from ITU-T X.690 (definite lengths, shortest form) for building test
certificates field by field, including deliberately wrong ones.
"""

import datetime


def length(n):
    if n < 0x80:
        return bytes([n])
    body = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(body)]) + body


def tlv(tag, content):
    return bytes([tag]) + length(len(content)) + content


def seq(*items):
    return tlv(0x30, b"".join(items))


def set_of(*items, sort=True):
    items = list(items)
    if sort:
        items.sort()
    return tlv(0x31, b"".join(items))


def integer(value):
    if isinstance(value, bytes):
        return tlv(0x02, value)
    n = (value.bit_length() + 8) // 8 if value >= 0 else ((-value - 1).bit_length() + 8) // 8
    return tlv(0x02, value.to_bytes(max(n, 1), "big", signed=True))


def oid_content(dotted):
    arcs = [int(a) for a in dotted.split(".")]
    out = bytearray()
    first = arcs[0] * 40 + arcs[1]
    for arc in [first] + arcs[2:]:
        groups = [arc & 0x7F]
        arc >>= 7
        while arc:
            groups.append(0x80 | (arc & 0x7F))
            arc >>= 7
        out += bytes(reversed(groups))
    return bytes(out)


def oid(dotted):
    return tlv(0x06, oid_content(dotted))


def null():
    return b"\x05\x00"


def boolean(value):
    return tlv(0x01, b"\xff" if value else b"\x00")


def octet_string(data):
    return tlv(0x04, data)


def bit_string(data, unused=0):
    return tlv(0x03, bytes([unused]) + data)


def utf8(text):
    return tlv(0x0C, text.encode())


def printable(text):
    return tlv(0x13, text.encode())


def utc_time(when):
    return tlv(0x17, when.strftime("%y%m%d%H%M%SZ").encode())


def generalized_time(when):
    return tlv(0x18, when.strftime("%Y%m%d%H%M%SZ").encode())


def time_value(when):
    """RFC 5280 4.1.2.5: UTCTime through 2049, GeneralizedTime from 2050."""
    return utc_time(when) if when.year < 2050 else generalized_time(when)


def explicit(n, content):
    return tlv(0xA0 | n, content)


def implicit(n, content, constructed=False):
    return tlv((0xA0 if constructed else 0x80) | n, content)


def name(*attributes, string=utf8):
    """A Name with one attribute per RDN; attributes are (oid, text) pairs."""
    rdns = []
    for attr_oid, text in attributes:
        rdns.append(set_of(seq(oid(attr_oid), string(text))))
    return seq(*rdns)


CN = "2.5.4.3"
O = "2.5.4.10"


def utc(y, mo=1, d=1, h=0, mi=0, s=0):
    return datetime.datetime(y, mo, d, h, mi, s, tzinfo=datetime.timezone.utc)


def epoch(when):
    return int(when.timestamp())
