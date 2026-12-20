#!/bin/slopsh
# slopsh-version: 1
set -eu

cd /build/src/slophello-0.1.0
mkdir -p "$DESTDIR/bin"
/deps/slopcc/bin/slopcc -c -I/deps/slopcc/include -o slophello.o slophello.c
/deps/slopcc/bin/slopld -static -o "$DESTDIR/bin/slophello" slophello.o \
    /deps/slopcc/lib/start.o /deps/slopcc/lib/libsloplibc.a
