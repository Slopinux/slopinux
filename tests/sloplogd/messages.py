"""Messages of the journal protocol (sloplogd/include/sloplogd.h), as they were sent on the day
they were added here. Every later sloplogd must accept the requests with the same effect, and every
later sloplog must understand the replies (D-266).

ONLY ADD to these lists. Never change or remove a message, also if a program does not understand it
any more: then the program is wrong, because the programs of one system can have different ages.
"""

# What a writer sends to log.sock, and (timestamp, pid, uid, gid, service, stream, payload) of the
# record that sloplogd stores. Without uid= and gid= the ids are sloplogd's own: None here.
RECORDS = [
    # slopinit, for itself and for a unit that runs as root.
    (b"RECORD 1766000000123456789 1 slopinit out 16\nslopinit: ready\n",
     (1766000000123456789, 1, None, None, "slopinit", "out", b"slopinit: ready\n")),
    # slopinit, for a unit with another user.
    (b"RECORD 1766000001000000000 301 web-app err 10 uid=1000 gid=1002\nunit line\n",
     (1766000001000000000, 301, 1000, 1002, "web-app", "err", b"unit line\n")),
    (b"RECORD 1766000002000000000 302 rootunit out 9 uid=0 gid=1002\nroot unit",
     (1766000002000000000, 302, 0, 1002, "rootunit", "out", b"root unit")),
    # The account programs.
    (b"RECORD 1766000003000000000 4242 login err 42\n"
     b"login: authentication failure for 'alice'\n",
     (1766000003000000000, 4242, None, None, "login", "err",
      b"login: authentication failure for 'alice'\n")),
    # The payload is counted, so it may hold anything, or be empty.
    (b"RECORD 1766000004000000000 77 binary out 32\n\x00\xffa\nRECORD 1 2 b out 3 \x1b[2J\nxxxx",
     (1766000004000000000, 77, None, None, "binary", "out",
      b"\x00\xffa\nRECORD 1 2 b out 3 \x1b[2J\nxxxx")),
    (b"RECORD 0 0 empty out 0\n", (0, 0, None, None, "empty", "out", b"")),
]

# What any program sends to /dev/log, and the ident and message of the record.
DATAGRAMS = [
    (b"sensor\ndevlog payload", ("sensor", b"devlog payload")),
    (b"my.app_2-x\nline one\nline two\n", ("my.app_2-x", b"line one\nline two\n")),
    (b"bad ident\x01\nodd", ("bad_ident_", b"odd")),
    (b"\nno ident", ("unknown", b"no ident")),
    (b"quiet\n", ("quiet", b"")),
]

# What a reader sends to logq.sock, and which records it gets when the journal holds RECORDS and
# then DATAGRAMS: their numbers in that order from 1, which are their sequence numbers too.
QUERIES = [
    # sloplog without and with -n, -u and -i, and what sloplog -f asks after the first answer.
    (b"QUERY tail=0 after=0\n", list(range(1, 12))),
    (b"QUERY tail=3 after=0\n", [9, 10, 11]),
    (b"QUERY service=login tail=0 after=0\n", [4]),
    (b"QUERY ident=sensor tail=0 after=0\n", [7]),
    (b"QUERY service=login ident=sensor tail=0 after=0\n", []),
    (b"QUERY tail=0 after=9\n", [10, 11]),
    # Each word is optional, and their order does not matter.
    (b"QUERY\n", list(range(1, 12))),
    (b"QUERY service=web-app\n", [2]),
    (b"QUERY ident=my.app_2-x\n", [8]),
    (b"QUERY tail=1\n", [11]),
    (b"QUERY after=10\n", [11]),
    (b"QUERY limit=2\n", [1, 2]),
    (b"QUERY limit=1 after=4 tail=3\n", [9]),
]

_ENTRIES = (b"ENTRY 1 1766000000123456789 1 0 0 0 slopinit - out 16\nslopinit: ready\n"
            b"ENTRY 2 1766000001000000000 301 1000 1002 0 web-app - err 10\nunit line\n"
            b"ENTRY 3 1766000002000000000 500 1001 1001 1 - sensor out 7\nreading")
_TEXT = (b"2025-12-17 19:33:20 slopinit[1]: slopinit: ready\n"
         b"2025-12-17 19:33:21 web-app[301] uid=1000 gid=1002!: unit line\n"
         b"2025-12-17 19:33:22 devlog:sensor[500] uid=1001 gid=1001: reading\n")
_SIX = (b"sloplog: 1 record(s) dropped because the journal could not be written\n"
        b"sloplog: 2 oversized /dev/log datagram(s) rejected\n"
        b"sloplog: 3 journal record(s) rate-limited\n"
        b"sloplog: 4 /dev/log ident(s) matched a managed service name\n"
        b"sloplog: 5 /dev/log datagram(s) had no credentials\n"
        b"sloplog: 6 malformed /dev/log datagram(s)\n")
_ALL = (_SIX + b"sloplog: 7 ingest connection(s) refused because all slots were in use\n"
        b"sloplog: 10 untrusted record(s) dropped by the storage quota\n")

# What sloplogd answers, and what sloplog prints for it to its output and its error output.
REPLIES = [
    ("today's", _ENTRIES + b"END 4 1 2 3 4 5 6 7 8 9 10\n", _TEXT, _ALL),
    ("today's without a record", b"END 1 0 0 0 0 0 0 0 0 0 0\n", b"", b""),
    # An older sloplogd: the last four counters came later.
    ("one without the last four counters", _ENTRIES + b"END 4 1 2 3 4 5 6\n", _TEXT, _SIX),
    ("one without counters", _ENTRIES + b"END 4\n", _TEXT, b""),
    # What a later sloplogd may add at the end of a line.
    ("one with more fields",
     _ENTRIES.replace(b" out 7\n", b" out 7 new 8\n") + b"END 4 1 2 3 4 5 6 7 8 9 10 11 new=12\n",
     _TEXT, _ALL),
]
