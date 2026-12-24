#!/bin/sh
# Host tests for the slopbox commands (Stage 4 #1-#4).
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac
BOX=${BOX:-$BUILD/bin/slopbox}
PYTHON=${PYTHON:-python3}
# slopbox-test-ubsan passes its own directory so make -j can run both suites (#68).
WORK=${SLOPBOX_TEST_WORK:-$BUILD/test/slopbox}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopbox-$stamp.txt"
log="$LOGS/slopbox-$stamp.log"
failures=0
checks=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
rm -rf "$WORK"
mkdir -p "$WORK" || exit 1
cd "$WORK" || exit 1
: >"$log"

fail() {
    checks=$((checks + 1))
    failures=$((failures + 1))
    echo "slopbox-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
}

pass() {
    checks=$((checks + 1))
}

check_status() {
    name=$1
    expected=$2
    shift 2
    if "$@" >>"$log" 2>&1; then actual=0; else actual=$?; fi
    if [ "$actual" -eq "$expected" ]; then
        pass
    else
        fail "$name: status $actual, expected $expected"
    fi
}

check_output() {
    name=$1
    expected=$2
    shift 2
    actual=$("$@" 2>>"$log")
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "$name: status $status"
    elif [ "$actual" != "$expected" ]; then
        fail "$name: expected '$expected', got '$actual'"
    else
        pass
    fi
}

check_contains() {
    name=$1
    needle=$2
    shift 2
    actual=$("$@" 2>>"$log")
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "$name: status $status"
    else
        case "$actual" in
            *"$needle"*) pass ;;
            *) fail "$name: output does not contain '$needle'" ;;
        esac
    fi
}

check_not_contains() {
    name=$1
    needle=$2
    shift 2
    actual=$("$@" 2>>"$log")
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "$name: status $status"
    else
        case "$actual" in
            *"$needle"*) fail "$name: output contains '$needle'" ;;
            *) pass ;;
        esac
    fi
}

check_no_line() {
    name=$1
    line=$2
    shift 2
    actual=$("$@" 2>>"$log")
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "$name: status $status"
    else
        case "
$actual
" in
            *"
$line
"*) fail "$name: output contains line '$line'" ;;
            *) pass ;;
        esac
    fi
}

check_exists() {
    name=$1
    path=$2
    if [ -e "$path" ]; then pass; else fail "$name: $path does not exist"; fi
}

check_missing() {
    name=$1
    path=$2
    if [ ! -e "$path" ] && [ ! -L "$path" ]; then pass; else fail "$name: $path exists"; fi
}

check_file_equal() {
    name=$1
    expected=$2
    actual=$3
    if cmp -s "$expected" "$actual"; then pass; else fail "$name: files differ"; fi
}

# echo and dispatch.
check_output "echo basic" "hello world" "$BOX" echo hello world
check_output "echo -n" "hello" "$BOX" echo -n hello
check_output "echo escapes" "a
b" "$BOX" echo -e 'a\nb'
check_output "echo -h is text" "-h" "$BOX" echo -h
check_output "echo --help is text" "--help" "$BOX" echo --help
printf 'x\ny\n' >echo-expected
"$BOX" echo -e 'x\ny' >echo-actual 2>>"$log"
check_file_equal "echo exact" echo-expected echo-actual

# Symlink dispatch.
ln -s "$BOX" echo
check_output "symlink dispatch" "hi" ./echo hi
check_output "symlink echo -h is text" "-h" ./echo -h
check_output "symlink echo --help is text" "--help" ./echo --help
check_status "unknown command" 2 "$BOX" definitely-not-a-command
check_status "help" 0 "$BOX" --help
check_status "short help" 0 "$BOX" -h
check_output "applet --help" "usage: ls [-a] [-1] [-d] [-l] [PATH...]" "$BOX" ls --help
check_output "applet -h" "usage: ls [-a] [-1] [-d] [-l] [PATH...]" "$BOX" ls -h
check_output "empty usage applet --help" "usage: pwd" "$BOX" pwd --help
check_output "empty usage applet -h" "usage: pwd" "$BOX" pwd -h
check_output "df --help" "usage: df [-h] [PATH...]" "$BOX" df --help

# cat, binary safe.
cp "$BOX" binary-source
"$BOX" cat binary-source >binary-copy 2>>"$log"
check_file_equal "cat binary" binary-source binary-copy
sh -c "'$BOX' cat <binary-source >binary-stdin-copy" 2>>"$log"
check_file_equal "cat binary stdin" binary-source binary-stdin-copy
check_output "cat stdin" "from-stdin" sh -c "printf from-stdin | '$BOX' cat"
check_output "cat dash stdin" "from-stdin" sh -c "printf from-stdin | '$BOX' cat -"
check_status "cat missing" 1 "$BOX" cat does-not-exist
"$BOX" cat binary-source >/dev/full 2>cat-write-err
cat_full_status=$?
if [ "$cat_full_status" -eq 1 ] && grep -q 'write error' cat-write-err; then
    pass
else
    fail "cat write error: status $cat_full_status or missing diagnostic"
fi
# Regression for issue #160: cat on a terminal writes each line before end of input.
if "$PYTHON" "$root/scripts/tests/slopbox-cat-pty-test.py" "$BOX" >>"$log" 2>&1; then
    pass
else
    fail "cat writes each line to a terminal before end of input"
fi

# pwd.
mkdir pwd-dir
cd pwd-dir
check_output "pwd" "$WORK/pwd-dir" "$BOX" pwd
cd ..

# mkdir/rmdir.
check_status "mkdir -p" 0 "$BOX" mkdir -p tree/a/b
check_exists "mkdir -p result" tree/a/b
check_status "mkdir existing" 1 "$BOX" mkdir tree
check_status "mkdir -m" 0 "$BOX" mkdir -m 700 tree/mode
if [ "$(stat -c %a tree/mode)" = 700 ]; then pass; else fail "mkdir -m mode"; fi
if [ "$(umask 022; "$BOX" mkdir -m 777 mode-open; stat -c %a mode-open)" = 777 ]; then
    pass
else
    fail "mkdir -m ignores the umask"
fi
if [ "$(umask 022; "$BOX" mkdir -p -m 555 mode-parent/child; stat -c %a mode-parent)" = 755 ]; then
    pass
else
    fail "mkdir -p parent uses the default mode"
fi
if [ "$(stat -c %a mode-parent/child)" = 555 ]; then
    pass
else
    fail "mkdir -p -m mode applies to the final directory"
fi
check_status "rmdir nonempty" 1 "$BOX" rmdir tree/a
check_status "rmdir empty" 0 "$BOX" rmdir tree/a/b
check_status "rmdir missing" 1 "$BOX" rmdir no-such-dir

# rm.
printf 'x' >rm-file
check_status "rm file" 0 "$BOX" rm rm-file
check_missing "rm file result" rm-file
check_status "rm missing" 1 "$BOX" rm rm-missing
check_status "rm -f missing" 0 "$BOX" rm -f rm-missing
mkdir -p rm-tree/sub
printf 'x' >rm-tree/sub/file
check_status "rm -r" 0 "$BOX" rm -r rm-tree
check_missing "rm -r result" rm-tree
mkdir rm-protected
touch rm-protected/marker
ln -s rm-protected rm-link
check_status "rm refuses directory symlink with slash" 1 "$BOX" rm -r rm-link/
check_exists "rm preserves symlink target contents" rm-protected/marker
mkdir rm-nested
ln -s ../rm-protected rm-nested/link
check_status "rm unlinks nested symlink" 0 "$BOX" rm -r rm-nested
check_exists "rm never descends through nested symlink" rm-protected/marker
check_status "removal guard unit test" 0 "$BUILD/bin/slopbox-guard-test"
mkdir -p rm-guard/sub
printf 'x' >rm-guard/sub/file
check_status "rm accepts ./prefix" 0 "$BOX" rm -rf ./rm-guard
check_missing "rm ./prefix result" rm-guard

# cp/mv.
printf 'copy me\n' >cp-source
check_status "cp" 0 "$BOX" cp cp-source cp-dest
printf 'copy me\n' >cp-expected
check_file_equal "cp content" cp-expected cp-dest
ln -s cp-dest cp-existing-link
check_status "cp follows existing target" 0 "$BOX" cp cp-source cp-existing-link
check_status "cp keeps existing link" 0 test -L cp-existing-link
ln -s cp-absent cp-dangling
check_status "cp refuses dangling link" 1 "$BOX" cp -p cp-source cp-dangling
check_missing "cp leaves dangling target absent" cp-absent
check_status "cp failed write publishes no partial file and keeps existing inode" 0 \
    "$PYTHON" - "$BOX" <<'PY'
import os
import resource
import signal
import subprocess
import sys
from pathlib import Path

Path("cp-large").write_bytes(b"x" * 8192)
existing = Path("cp-existing")
existing.write_bytes(b"old")
os.link(existing, "cp-existing-alias")
def limit_copy():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (1024, 1024))

for target in (existing, Path("cp-new")):
    result = subprocess.run([sys.argv[1], "cp", "-p", "cp-large", target],
                            preexec_fn=limit_copy, capture_output=True)
    if result.returncode != 1 or b"File too large" not in result.stderr:
        sys.exit(f"expected a failed write: {result!r}")
    if target == existing:
        if not existing.samefile("cp-existing-alias"):
            sys.exit("existing destination replaced")
    elif os.path.lexists(target):
        sys.exit("partial file left at new destination")
PY
cp cp-source cp-special
chmod 6755 cp-special
check_status "cp -p special source" 0 "$BOX" cp -p cp-special cp-ordinary
check_status "cp never grants setuid" 1 test -u cp-ordinary
check_status "cp never grants setgid" 1 test -g cp-ordinary
mkdir cp-dir
check_status "cp into dir" 0 "$BOX" cp cp-source cp-dir
check_file_equal "cp into dir content" cp-expected cp-dir/cp-source
check_status "cp missing" 1 "$BOX" cp missing-source cp-dest2
printf 'same\n' >cp-same
check_status "cp refuses the same file" 1 "$BOX" cp cp-same ./cp-same
check_exists "cp same file keeps the source" cp-same
printf 'hard\n' >cp-hard1
ln cp-hard1 cp-hard2
check_status "cp refuses hard links" 1 "$BOX" cp cp-hard1 cp-hard2
check_exists "cp hard link keeps the destination" cp-hard2
printf 'original\n' >cp-existing
check_status "cp rejects a non-regular source" 1 "$BOX" cp /dev/null cp-existing
check_output "cp failure keeps the destination" "original" cat cp-existing
mkdir cp-slash-src cp-slash-dest
printf 's\n' >cp-slash-src/x
check_status "cp trailing slash directory source" 1 "$BOX" cp cp-slash-src/ cp-slash-dest
check_exists "cp trailing slash keeps the destination" cp-slash-dest
check_status "mv" 0 "$BOX" mv cp-dest cp-moved
check_missing "mv old" cp-dest
check_exists "mv new" cp-moved
check_status "mv into dir" 0 "$BOX" mv cp-moved cp-dir
check_exists "mv into dir result" cp-dir/cp-moved
mkdir -p mv-slash-src mv-slash-dest
printf 's\n' >mv-slash-src/x
check_status "mv directory with trailing slash" 0 "$BOX" mv mv-slash-src/ mv-slash-dest
check_exists "mv trailing slash result" mv-slash-dest/mv-slash-src/x
check_missing "mv trailing slash source" mv-slash-src
check_status "mv missing" 1 "$BOX" mv missing-source nowhere

# ln/readlink.
printf 'link\n' >link-target
check_status "ln hard" 0 "$BOX" ln link-target link-hard
check_status "ln -s" 0 "$BOX" ln -s link-target link-sym
check_output "readlink" "link-target" "$BOX" readlink link-sym
check_status "readlink missing" 1 "$BOX" readlink missing-link
check_status "ln -f" 0 "$BOX" ln -sf link-target link-sym
check_output "readlink -f result" "link-target" "$BOX" readlink link-sym

# ls.
mkdir ls-dir
printf a >ls-dir/b
printf b >ls-dir/a
printf c >ls-dir/.hidden
check_output "ls sorted" "a
b" "$BOX" ls ls-dir
check_contains "ls -a" ".hidden" "$BOX" ls -a ls-dir
check_contains "ls -l" "b" "$BOX" ls -l ls-dir
ln -s missing-target ls-dangling
check_contains "ls -l dangling symlink" "ls-dangling -> missing-target" "$BOX" ls -l ls-dangling
check_output "ls -d" "ls-dir" "$BOX" ls -d ls-dir
check_status "ls missing" 1 "$BOX" ls missing-dir
# Regression for issue #26: no entries is not an error.
mkdir ls-empty
if "$BOX" ls ls-empty >ls-empty-out 2>ls-empty-err &&
   [ ! -s ls-empty-out ] && [ ! -s ls-empty-err ]; then
    pass
else
    fail "ls empty directory: status, output or diagnostic"
fi
mkdir ls-hidden-only
printf c >ls-hidden-only/.hidden
if "$BOX" ls ls-hidden-only >ls-hidden-out 2>ls-hidden-err &&
   [ ! -s ls-hidden-out ] && [ ! -s ls-hidden-err ]; then
    pass
else
    fail "ls hidden-only directory: status, output or diagnostic"
fi
check_contains "ls -a hidden-only" ".hidden" "$BOX" ls -a ls-hidden-only
if "$BOX" ls missing-dir >ls-missing-out 2>ls-missing-err; then
    fail "ls missing: no error status"
elif grep -q 'No such file or directory' ls-missing-err &&
     ! grep -q 'Success' ls-missing-err; then
    pass
else
    fail "ls missing: wrong diagnostic"
fi

# head/tail.
printf '1\n2\n3\n4\n5\n' >lines
printf '1\n2\n' >head-expected
"$BOX" head -n 2 lines >head-actual 2>>"$log"
check_file_equal "head" head-expected head-actual
printf '4\n5\n' >tail-expected
"$BOX" tail -n 2 lines >tail-actual 2>>"$log"
check_file_equal "tail" tail-expected tail-actual
check_output "head defaults" "1
2
3
4
5" "$BOX" head lines
check_output "tail -n 0" "" "$BOX" tail -n 0 lines
check_status "head missing" 1 "$BOX" head missing
check_output "head stdin" "1
2
3
4
5" sh -c "printf '1\\n2\\n3\\n4\\n5\\n' | '$BOX' head"
check_output "head -n stdin" "1" sh -c "printf '1\\n2\\n3\\n' | '$BOX' head -n 1"
check_output "head -n -- file" "1" "$BOX" head -n 1 -- lines
check_output "tail -n -- file" "5" "$BOX" tail -n 1 -- lines
check_output "head -- stdin" "1
2" sh -c "printf '1\\n2\\n' | '$BOX' head --"
check_output "tail stdin" "4
5" sh -c "printf '1\\n2\\n3\\n4\\n5\\n' | '$BOX' tail -n 2"
printf 'a\nb\nc' >tail-unterminated
check_output "tail unterminated" "c" "$BOX" tail -n 1 tail-unterminated
check_output "tail two unterminated" "b
c" "$BOX" tail -n 2 tail-unterminated
printf 'a\nb\nc\n' >tail-terminated
check_output "tail terminated" "c" "$BOX" tail -n 1 tail-terminated

# wc.
printf 'one two\nthree\n' >words
check_output "wc default file" "2 3 14" "$BOX" wc words
check_output "wc -l" "2" "$BOX" wc -l words
check_output "wc -w" "3" "$BOX" wc -w words
check_output "wc -c" "14" "$BOX" wc -c words
check_output "wc default stdin" "2 3 14" sh -c "printf 'one two\\nthree\\n' | '$BOX' wc"
check_output "wc -l stdin" "2" sh -c "printf 'one two\\nthree\\n' | '$BOX' wc -l"
check_output "wc -w stdin" "3" sh -c "printf 'one two\\nthree\\n' | '$BOX' wc -w"
check_output "wc -c stdin" "14" sh -c "printf 'one two\\nthree\\n' | '$BOX' wc -c"
check_output "wc -l explicit stdin" "2" sh -c "printf 'one two\\nthree\\n' | '$BOX' wc -l -"
check_output "wc -- FILE" "2 3 14" "$BOX" wc -- words
cp words ./-words
check_output "wc -l -- -words" "2" "$BOX" wc -l -- -words
check_status "wc missing" 1 "$BOX" wc missing

# touch/chmod/chown.
check_status "touch creates" 0 "$BOX" touch touched
check_exists "touch result" touched
check_status "touch -c missing" 0 "$BOX" touch -c missing-touched
check_missing "touch -c result" missing-touched
printf 't\n' >touch-target
ln -s touch-target touch-link
touch -d '2020-01-01 00:00:00' touch-target
touch_before=$(stat -c %Y touch-target)
check_status "touch -a symlink" 0 "$BOX" touch -a touch-link
if [ "$(stat -c %Y touch-target)" = "$touch_before" ]; then
    pass
else
    fail "touch -a symlink changed the target mtime"
fi
ln -s touch-created touch-dangling
check_status "touch dangling symlink" 0 "$BOX" touch touch-dangling
check_exists "touch dangling symlink creates the target" touch-created
ln -s touch-c-missing touch-c-dangling
check_status "touch -c dangling symlink" 0 "$BOX" touch -c touch-c-dangling
check_missing "touch -c dangling result" touch-c-missing
check_status "chmod" 0 "$BOX" chmod 640 touched
if [ "$(stat -c %a touched)" = 640 ]; then pass; else fail "chmod mode"; fi
uid=$(id -u)
gid=$(id -g)
user_name=$(id -un)
group_name=$(id -gn)
check_status "chown" 0 "$BOX" chown "$uid:$gid" touched
check_status "chmod missing" 1 "$BOX" chmod 600 missing-mode
check_status "chown missing" 1 "$BOX" chown "$uid:$gid" missing-owner

# stat.
check_contains "stat file" "Size: 0" "$BOX" stat touched
check_status "stat missing" 1 "$BOX" stat missing-stat

# system information.
check_output "uname -s" "Linux" "$BOX" uname -s
check_contains "uname -a" "Linux" "$BOX" uname -a
check_contains "env" "SLOPBOX_TEST=yes" env SLOPBOX_TEST=yes "$BOX" env
check_contains "date" "$(date +%Y)" "$BOX" date +%Y
check_contains "id" "uid=" "$BOX" id
check_contains "id name" "uid=$uid($user_name)" "$BOX" id
check_contains "id gid name" "gid=$gid($group_name)" "$BOX" id
check_contains "id -u" "$(id -u)" "$BOX" id -u
check_output "whoami" "$user_name" "$BOX" whoami

# printf.
check_output "printf string/int/hex" "hi 42 ff" "$BOX" printf '%s %d %x' hi 42 255
check_output "printf escapes" "a	b" "$BOX" printf 'a\tb'
check_output "printf percent" "%" "$BOX" printf '%%'
check_output "printf missing arg" "" "$BOX" printf '%s'
check_output "printf width" "   hi" "$BOX" printf '%5s' hi
check_status "printf bad conversion" 2 "$BOX" printf '%q' x
check_status "printf star" 2 "$BOX" printf '%*s' 3 x
check_output "printf %c letter" "A" "$BOX" printf '%c' A
check_output "printf %c digit" "6" "$BOX" printf '%c' 65
check_output "printf %c empty" "" "$BOX" printf '%c' ''
# POSIX: the format is reused until every argument is consumed.
check_output "printf reuses the format" "1
2
3" "$BOX" printf '%d\n' 1 2 3
check_output "printf pads a partial last pass" "a-b
c-" "$BOX" printf '%s-%s\n' a b c
check_output "printf without conversions runs once" "x" "$BOX" printf 'x\n' a b
check_output "printf \\c ends every pass" "a" "$BOX" printf '%s\c' a b
check_status "printf bad argument in a later pass" 1 "$BOX" printf '%d\n' 1 x
check_status "printf invalid number" 1 "$BOX" printf '%d' nope
if "$BOX" printf '%d' nope 2>printf-invalid-err; then
    fail "printf invalid number: no diagnostic"
elif grep -q 'invalid number' printf-invalid-err; then
    pass
else
    fail "printf invalid number: wrong diagnostic"
fi
check_status "printf unsigned overflow" 1 "$BOX" printf '%d' 18446744073709551615
check_status "printf negative overflow" 1 "$BOX" printf '%d' -9223372036854775809
if "$BOX" printf '%d' 18446744073709551615 2>printf-range-err; then
    fail "printf range error: no diagnostic"
elif grep -q 'out of range' printf-range-err; then
    pass
else
    fail "printf range error: wrong diagnostic"
fi
check_output "printf LLONG_MAX" "9223372036854775807" "$BOX" printf '%d' 9223372036854775807
check_output "printf LLONG_MIN" "-9223372036854775808" "$BOX" printf '%d' -9223372036854775808
# Regression for issue #159: a failed write or flush prints a diagnostic and exits 1.
sh -c "'$BOX' printf a >&- 2>printf-closed-err"
printf_closed_status=$?
if [ "$printf_closed_status" -eq 1 ] && grep -q 'write error' printf-closed-err; then
    pass
else
    fail "printf closed stdout: status $printf_closed_status, expected 1 and a write error diagnostic"
fi
sh -c "'$BOX' printf 'a\n' >&- 2>printf-closed-newline-err"
printf_closed_newline_status=$?
if [ "$printf_closed_newline_status" -eq 1 ] &&
   grep -q 'write error' printf-closed-newline-err; then
    pass
else
    fail "printf closed stdout with newline: status $printf_closed_newline_status, expected 1 and a write error diagnostic"
fi

# Fill sloplibc's 4096-byte buffer. The backslash of an unknown escape
# triggers the flush. A trailing bad format distinguishes immediate error
# handling from ignoring that write and reporting the later usage error.
full=$(printf '%04096d' 0)
"$BOX" printf "${full}\\q%" >&- 2>printf-escape-err
escape_status=$?
if [ "$escape_status" -eq 1 ] && grep -q 'write error' printf-escape-err; then
    pass
else
    fail "printf ignored the failed flush at an unknown escape (status $escape_status)"
fi

# A failed buffered or immediate stdout write is reported exactly once (#288).
full_output() {
    name=$1
    printf 'a' | "$BOX" "$@" >/dev/full 2>write-err
    status=$?
    printf '%s: write error\n' "$name" >write-expected
    if [ "$status" -eq 1 ] && cmp -s write-expected write-err; then
        pass
    else
        fail "$*: /dev/full status $status; stderr: $(cat write-err)"
    fi
}
full_output echo -n a
full_output echo a
full_output head
full_output tail
full_output wc
full_output wc words words
full_output printf 'a\n'
full_output uname --help
full_output pwd

check_full_write() {
    name=$1
    shift
    "$@" >/dev/full 2>new-write-err
    status=$?
    if [ "$status" -eq 1 ] && grep -q 'write error' new-write-err; then
        pass
    else
        fail "$name: /dev/full status $status, stderr: $(cat new-write-err)"
    fi
}

# strings.
printf 'abc\000hello\tworld\nxy\000hi789!\000\377end\000' >strings-bin
printf 'hello\tworld\nhi789!\n' >strings-expected
"$BOX" strings strings-bin >strings-out 2>>"$log"
check_file_equal "strings default" strings-expected strings-out
printf 'abc\nhello\tworld\nxy\nhi789!\nend\n' >strings-min2-expected
"$BOX" strings -n 2 strings-bin >strings-min2-out 2>>"$log"
check_file_equal "strings -n 2" strings-min2-expected strings-min2-out
"$BOX" strings -n2 strings-bin >strings-attached-out 2>>"$log"
check_file_equal "strings -n2 attached" strings-min2-expected strings-attached-out
printf '\001\001\001\001\001\001\001\001\001\001hi\000' >strings-offset
printf '%7d hi\n' 10 >strings-d-expected
printf '%7x hi\n' 10 >strings-x-expected
printf '%7o hi\n' 10 >strings-o-expected
"$BOX" strings -n 2 -t d strings-offset >strings-d-out 2>>"$log"
check_file_equal "strings -t d" strings-d-expected strings-d-out
"$BOX" strings -n 2 -t x strings-offset >strings-x-out 2>>"$log"
check_file_equal "strings -t x" strings-x-expected strings-x-out
"$BOX" strings -n 2 -t o strings-offset >strings-o-out 2>>"$log"
check_file_equal "strings -t o" strings-o-expected strings-o-out
check_output "strings stdin" "one
two" sh -c "printf 'one\\000two\\000' | '$BOX' strings -n 2"
check_output "strings multiple files" "ab
ab
cd" sh -c "printf 'ab\\000ab\\000' > strings-s1; printf 'cd\\000' > strings-s2; '$BOX' strings -n 2 strings-s1 strings-s2"
check_status "strings -n 0" 2 "$BOX" strings -n 0 strings-bin
check_status "strings -t invalid" 2 "$BOX" strings -t q strings-bin
check_status "strings missing option value" 2 "$BOX" strings -n
check_status "strings missing file" 1 "$BOX" strings missing-strings-file
check_full_write "strings write error" "$BOX" strings -n 1 strings-bin

# xxd.
printf 'abcdefghijklmnopqrstuvwxyz' >xxd-input
printf '00000000: 6162 6364 6566 6768 696a 6b6c 6d6e 6f70  abcdefghijklmnop\n00000010: 7172 7374 7576 7778 797a                 qrstuvwxyz\n' >xxd-expected
"$BOX" xxd xxd-input >xxd-out 2>>"$log"
check_file_equal "xxd default" xxd-expected xxd-out
printf '00000000: 6162 6364 65%29sabcde\n' '' >xxd-l5-expected
"$BOX" xxd -l 5 xxd-input >xxd-l5-out 2>>"$log"
check_file_equal "xxd -l 5" xxd-l5-expected xxd-l5-out
printf '0000000a: 6b6c 6d6e 6f%29sklmno\n' '' >xxd-s10-expected
"$BOX" xxd -s 10 -l 5 xxd-input >xxd-s10-out 2>>"$log"
check_file_equal "xxd -s 10 -l 5" xxd-s10-expected xxd-s10-out
check_output "xxd -c 8 -l 8" "00000000: 6162 6364 6566 6768  abcdefgh" "$BOX" xxd -c 8 -l 8 xxd-input
check_output "xxd -p" "6162636465666768696a6b6c6d6e6f707172737475767778797a" "$BOX" xxd -p xxd-input
check_output "xxd -p -l 5" "6162636465" "$BOX" xxd -p -l 5 xxd-input
check_output "xxd -p -c 4" "61626364
65666768
696a6b6c" "$BOX" xxd -p -c 4 -l 12 xxd-input
printf '\377\000\341' >xxd-upper-input
printf '00000000: FF00 E1%34s...\n' '' >xxd-upper-expected
"$BOX" xxd -u xxd-upper-input >xxd-upper-out 2>>"$log"
check_file_equal "xxd -u" xxd-upper-expected xxd-upper-out
printf 'abcdefg' >xxd-hex-input
printf '6162 6364\n65 66\n67\n' >xxd-hex
"$BOX" xxd -rp xxd-hex >xxd-rp-out 2>>"$log"
check_file_equal "xxd -rp" xxd-hex-input xxd-rp-out
"$BOX" xxd xxd-input >xxd-dump
"$BOX" xxd -r xxd-dump >xxd-roundtrip
check_file_equal "xxd -r roundtrip" xxd-input xxd-roundtrip
printf '00000005: 6869\n' >xxd-gap-dump
"$BOX" xxd -r xxd-gap-dump >xxd-gap-out 2>>"$log"
printf '\000\000\000\000\000hi' >xxd-gap-expected
check_file_equal "xxd -r zero gap" xxd-gap-expected xxd-gap-out
printf '00000004:\n' >xxd-empty-record
check_status "xxd rejects offset without data" 1 sh -c '"$1" xxd -r xxd-empty-record >xxd-no-padding' sh "$BOX"
check_file_equal "xxd emits no padding for empty record" /dev/null xxd-no-padding
printf 'old contents longer than the dump%80s' '' >xxd-outfile
"$BOX" xxd -l 4 xxd-input >xxd-outfile-stdout
"$BOX" xxd -l 4 xxd-input xxd-outfile >/dev/null 2>>"$log"
check_file_equal "xxd output file" xxd-outfile-stdout xxd-outfile
check_output "xxd -p stdin" "616263" sh -c "printf abc | '$BOX' xxd -p"
check_status "xxd bad length" 2 "$BOX" xxd -l nope xxd-input
check_status "xxd bad columns" 2 "$BOX" xxd -c 0 xxd-input
check_status "xxd reverse with limit" 2 "$BOX" xxd -r -l 1 xxd-dump
check_status "xxd missing file" 1 "$BOX" xxd missing-xxd-file
check_status "xxd malformed line" 1 sh -c "printf '00000000: 6\\n' | '$BOX' xxd -r"
check_status "xxd odd plain hex" 1 sh -c "printf '6\\n' | '$BOX' xxd -rp"
check_status "xxd invalid plain hex" 1 sh -c "printf 'zz\\n' | '$BOX' xxd -rp"
cp xxd-dump xxd-same
check_status "xxd refuses the same file" 1 "$BOX" xxd -r xxd-same xxd-same
check_file_equal "xxd same file is unchanged" xxd-dump xxd-same
check_status "xxd refuses stdin as output" 1 "$BOX" xxd - xxd-same <xxd-same
check_file_equal "xxd preserves stdin" xxd-dump xxd-same
cp xxd-dump xxd-source
ln xxd-source xxd-alias
check_status "xxd refuses hard link to stdin" 1 "$BOX" xxd -r - xxd-alias <xxd-source
check_file_equal "xxd preserves hard-linked stdin" xxd-dump xxd-source
check_full_write "xxd write error" "$BOX" xxd xxd-input

# hexdump.
printf 'abcdefghijklmnopqrst' >hexdump-input
printf '0000000 6261 6463 6665 6867 6a69 6c6b 6e6d 706f\n0000010 7271 7473%30s\n0000014\n' '' >hexdump-default-expected
"$BOX" hexdump hexdump-input >hexdump-default-out 2>>"$log"
check_file_equal "hexdump default" hexdump-default-expected hexdump-default-out
printf '00000000  61 62 63 64 65 66 67 68  69 6a 6b 6c 6d 6e 6f 70  |abcdefghijklmnop|\n00000010  71 72 73 74%39s|qrst|\n00000014\n' '' >hexdump-c-expected
"$BOX" hexdump -C hexdump-input >hexdump-c-out 2>>"$log"
check_file_equal "hexdump -C" hexdump-c-expected hexdump-c-out
printf '0000000    6261    6463    0065%40s\n0000005\n' '' >hexdump-x-expected
"$BOX" hexdump -x -n 5 hexdump-input >hexdump-x-out 2>>"$log"
check_file_equal "hexdump -x" hexdump-x-expected hexdump-x-out
printf '0000000 141 142 143 144 145%44s\n0000005\n' '' >hexdump-b-expected
"$BOX" hexdump -b -n 5 hexdump-input >hexdump-b-out 2>>"$log"
check_file_equal "hexdump -b" hexdump-b-expected hexdump-b-out
printf '0000000 6261 6463 0065%25s\n0000005\n' '' >hexdump-n5-expected
"$BOX" hexdump -n 5 hexdump-input >hexdump-n5-out 2>>"$log"
check_file_equal "hexdump -n 5" hexdump-n5-expected hexdump-n5-out
printf 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa' >hexdump-forty
check_contains "hexdump squeezes duplicate rows" "*" "$BOX" hexdump -C hexdump-forty
check_no_line "hexdump -v disables squeezing" "*" "$BOX" hexdump -C -v hexdump-forty
check_contains "hexdump -s offset" "00000003  64 65 66 67" "$BOX" hexdump -C -s 3 -n 4 hexdump-input
check_contains "hexdump -s final offset" "00000007" "$BOX" hexdump -C -s 3 -n 4 hexdump-input
check_output "hexdump -n 0" "" "$BOX" hexdump -n 0 hexdump-input
: >hexdump-empty
check_output "hexdump empty file" "" "$BOX" hexdump -C hexdump-empty
check_status "hexdump conflicting formats" 2 "$BOX" hexdump -C -x hexdump-input
check_status "hexdump unknown option" 2 "$BOX" hexdump -z hexdump-input
check_status "hexdump missing -n value" 2 "$BOX" hexdump -n
check_status "hexdump invalid offset" 2 "$BOX" hexdump -s -1 hexdump-input
check_status "hexdump missing file" 1 "$BOX" hexdump missing-hexdump-file
check_full_write "hexdump write error" "$BOX" hexdump -C hexdump-input

# base64.
printf 'hello world\n' >base64-text
check_output "base64 encodes" "aGVsbG8gd29ybGQK" "$BOX" base64 base64-text
printf 'ab' >base64-two
check_output "base64 two bytes" "YWI=" "$BOX" base64 base64-two
printf 'abc' >base64-three
check_output "base64 three bytes" "YWJj" "$BOX" base64 base64-three
check_output "base64 stdin" "YWJj" sh -c "printf abc | '$BOX' base64"
check_output "base64 decodes" "hello world" sh -c "printf 'aGVsbG8gd29ybGQK' | '$BOX' base64 -d"
check_output "base64 unpadded decode" "hello" sh -c "printf 'aGVsbG8' | '$BOX' base64 -d"
check_output "base64 whitespace decode" "hello" sh -c "printf ' aGVs\\tbG8K\\n' | '$BOX' base64 -d"
check_output "base64 empty encode" "" sh -c "'$BOX' base64 </dev/null"
check_output "base64 empty decode" "" sh -c "'$BOX' base64 -d </dev/null"
printf '\000\001\002\377hello' >base64-binary
"$BOX" base64 base64-binary >base64-binary-encoded 2>>"$log"
"$BOX" base64 -d base64-binary-encoded >base64-binary-decoded 2>>"$log"
check_file_equal "base64 binary roundtrip" base64-binary base64-binary-decoded
printf 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa' >base64-sixty
"$BOX" base64 base64-sixty >base64-long 2>>"$log"
check_output "base64 wraps at 76 columns" "2" "$BOX" wc -l base64-long
"$BOX" base64 -d base64-long >base64-long-decoded 2>>"$log"
check_file_equal "base64 long roundtrip" base64-sixty base64-long-decoded
printf '%%%%' >base64-bad
check_status "base64 invalid character" 1 "$BOX" base64 -d base64-bad
printf 'YQ=' >base64-bad
check_status "base64 truncated padding" 1 "$BOX" base64 -d base64-bad
printf 'YQ===' >base64-bad
check_status "base64 excess padding" 1 "$BOX" base64 -d base64-bad
printf 'YQ==A' >base64-bad
check_status "base64 data after padding" 1 "$BOX" base64 -d base64-bad
if "$BOX" base64 -d base64-bad >/dev/null 2>base64-err; then
    fail "base64 invalid input: no error status"
elif [ "$?" -eq 1 ] && grep -q 'invalid input' base64-err; then
    pass
else
    fail "base64 invalid input: missing diagnostic"
fi
check_status "base64 missing file" 1 "$BOX" base64 missing-base64-file
check_status "base64 unknown option" 2 "$BOX" base64 -x
check_full_write "base64 write error" "$BOX" base64 base64-three

# tee.
printf 'one\ntwo\n' >tee-expected
printf 'one\ntwo\n' | "$BOX" tee tee-file1 tee-file2 >tee-stdout 2>>"$log"
check_file_equal "tee stdout" tee-expected tee-stdout
check_file_equal "tee first file" tee-expected tee-file1
check_file_equal "tee second file" tee-expected tee-file2
printf 'three\n' | "$BOX" tee -a tee-file1 >/dev/null 2>>"$log"
printf 'one\ntwo\nthree\n' >tee-append-expected
check_file_equal "tee -a appends" tee-append-expected tee-file1
printf 'new\n' | "$BOX" tee tee-file1 >/dev/null 2>>"$log"
printf 'new\n' >tee-trunc-expected
check_file_equal "tee truncates by default" tee-trunc-expected tee-file1
printf '\000\377x\n' >tee-binary-expected
"$BOX" tee tee-binary-file <tee-binary-expected >tee-binary-stdout 2>>"$log"
check_file_equal "tee binary file" tee-binary-expected tee-binary-file
check_file_equal "tee binary stdout" tee-binary-expected tee-binary-stdout
if printf 'x\n' | "$BOX" tee no-such-dir/out tee-good >/dev/null 2>tee-open-err; then
    tee_open_status=0
else
    tee_open_status=$?
fi
if [ "$tee_open_status" -eq 1 ] && grep -q 'no-such-dir/out' tee-open-err; then
    pass
else
    fail "tee open failure: status $tee_open_status or missing diagnostic"
fi
check_output "tee continues after an open failure" "x" cat tee-good
printf 'kept\n' >tee-kept-expected
if printf 'kept\n' | "$BOX" tee tee-kept >/dev/full 2>tee-full-err; then
    tee_full_status=0
else
    tee_full_status=$?
fi
if [ "$tee_full_status" -eq 1 ] && grep -q 'write error' tee-full-err; then
    pass
else
    fail "tee stdout write failure: status $tee_full_status or missing diagnostic"
fi
check_file_equal "tee keeps writing files after stdout failure" tee-kept-expected tee-kept
check_status "tee survives a closed stdout pipe" 0 "$PYTHON" - "$BOX" <<'PY'
import os
from pathlib import Path
import subprocess
import sys

data = bytes(range(256)) * 128
reader, writer = os.pipe()
os.close(reader)
with os.fdopen(writer, "wb") as pipe:
    result = subprocess.run([sys.argv[1], "tee", "tee-left", "tee-right"],
                            input=data, stdout=pipe, stderr=subprocess.PIPE)
if result.returncode != 1 or result.stderr.count(b"standard output: write error") != 1:
    sys.exit(f"tee returned {result.returncode}: {result.stderr!r}")
for name in ("tee-left", "tee-right"):
    if Path(name).read_bytes() != data:
        sys.exit(f"incomplete output: {name}")
PY
for target in "" no-such-dir/out /dev/full; do
    check_status "tee stops after all outputs fail ($target)" 0 "$PYTHON" - "$BOX" "$target" <<'PY'
import os
import subprocess
import sys

reader, writer = os.pipe()
os.close(reader)
args = [sys.argv[1], "tee"]
if sys.argv[2]:
    args.append(sys.argv[2])
with os.fdopen(writer, "wb") as pipe, open("/dev/zero", "rb") as source:
    result = subprocess.run(args, stdin=source, stdout=pipe, timeout=2)
if result.returncode != 1:
    sys.exit(f"tee returned {result.returncode}")
PY
done
tee_closed_status=0
"$BOX" tee tee-closed <tee-expected >&- 2>tee-closed-err || tee_closed_status=$?
if [ "$tee_closed_status" -eq 1 ] && grep -q 'standard output' tee-closed-err; then
    pass
else
    fail "tee closed stdout: status $tee_closed_status or missing diagnostic"
fi
check_file_equal "tee copies once with stdout closed" tee-expected tee-closed
if printf 'x\n' | "$BOX" tee /dev/full >/dev/null 2>tee-file-err; then
    tee_file_status=0
else
    tee_file_status=$?
fi
if [ "$tee_file_status" -eq 1 ] && grep -q '/dev/full' tee-file-err; then
    pass
else
    fail "tee file write failure: status $tee_file_status or missing diagnostic"
fi
check_status "tee unknown option" 2 "$BOX" tee -x
# With stderr closed, no output file may become descriptor 2 and collect messages.
check_status "tee fails with stderr closed" 1 \
    sh -c '"$1" tee tee-noerr no-such-dir/out <tee-expected >/dev/null 2>&-' sh "$BOX"
check_file_equal "tee keeps messages out of files with stderr closed" tee-expected tee-noerr
printf '00000000: 6162 6364\nzz bad\n' >xxd-bad-second
printf 'abcd' >xxd-bad-expected
check_status "xxd fails with stderr closed" 1 \
    sh -c '"$1" xxd -r - xxd-noerr <xxd-bad-second 2>&-' sh "$BOX"
check_file_equal "xxd keeps messages out of its output with stderr closed" xxd-bad-expected xxd-noerr

# cut.
printf 'a:b:c\nd:e:f\nplain\n' >cut-fields
check_output "cut fields" "a:c
d:f
plain" "$BOX" cut -d : -f 1,3 cut-fields
check_output "cut attached options" "a:c
d:f
plain" "$BOX" cut -d: -f1,3 cut-fields
check_output "cut open field range" "b:c
e:f
plain" "$BOX" cut -d : -f 2- cut-fields
check_output "cut suppresses delimiterless lines" "c
f" "$BOX" cut -s -d : -f 3 cut-fields
check_output "cut keeps delimiterless lines" "c
f
plain" "$BOX" cut -d : -f 3 cut-fields
check_output "cut duplicate positions once" "a
d
plain" "$BOX" cut -d : -f 1,1 cut-fields
printf 'abcdef\n' >cut-bytes
check_output "cut byte range" "bcd" "$BOX" cut -b 2-4 cut-bytes
check_output "cut byte list" "ac" "$BOX" cut -b 1,3 cut-bytes
check_output "cut byte open range" "abef" "$BOX" cut -b -2,5- cut-bytes
check_output "cut -c attached" "bcd" "$BOX" cut -c2-4 cut-bytes
printf 'a\000b\001c\n' >cut-binary
printf 'a\000c\n' >cut-binary-expected
"$BOX" cut -b 1,2,5 cut-binary >cut-binary-out 2>>"$log"
check_file_equal "cut binary bytes" cut-binary-expected cut-binary-out
printf 'x:y\n' >cut-file1
printf 'p:q\n' >cut-file2
check_output "cut multiple files" "y
q" "$BOX" cut -d: -f2 cut-file1 cut-file2
check_output "cut stdin" "y" sh -c "printf 'x:y\\n' | '$BOX' cut -d : -f 2"
check_status "cut no mode" 2 "$BOX" cut cut-bytes
check_status "cut missing list" 2 "$BOX" cut -f
check_status "cut zero position" 2 "$BOX" cut -f 0 cut-fields
check_status "cut descending range" 2 "$BOX" cut -f 3-1 cut-fields
check_status "cut empty list item" 2 "$BOX" cut -f 1,,2 cut-fields
check_status "cut conflicting modes" 2 "$BOX" cut -b 1 -f 1 cut-bytes
check_status "cut -s with bytes" 2 "$BOX" cut -s -b 1 cut-bytes
check_status "cut multi-character delimiter" 2 "$BOX" cut -d ab -f 1 cut-fields
check_status "cut delimiter with bytes" 2 "$BOX" cut -d : -b 1 cut-bytes
check_status "cut missing file" 1 "$BOX" cut -b 1 missing-cut-file
check_full_write "cut write error" "$BOX" cut -b 1 cut-bytes

# seq.
check_output "seq default" "1
2
3" "$BOX" seq 3
check_output "seq first last" "2
3
4" "$BOX" seq 2 4
check_output "seq increment" "1
3
5" "$BOX" seq 1 2 5
check_output "seq descending" "5
3
1" "$BOX" seq 5 -2 1
check_output "seq negative start" "-2
-1
0
1
2" "$BOX" seq -2 2
check_output "seq empty forward" "" "$BOX" seq 5 2
check_output "seq empty descending" "" "$BOX" seq 1 -1 3
check_output "seq equal endpoints" "7" "$BOX" seq 7 7
check_output "seq maximum" "9223372036854775807" "$BOX" seq 9223372036854775807 9223372036854775807
check_output "seq near maximum" "9223372036854775806
9223372036854775807" "$BOX" seq 9223372036854775806 1 9223372036854775807
check_output "seq minimum" "-9223372036854775808
-9223372036854775807" "$BOX" seq -9223372036854775808 1 -9223372036854775807
check_output "seq huge step stops" "1" "$BOX" seq 1 9223372036854775807 3
if "$BOX" seq 1 0 3 2>seq-zero-err >/dev/null; then
    fail "seq zero increment: no error status"
elif [ "$?" -eq 1 ] && grep -q 'increment' seq-zero-err; then
    pass
else
    fail "seq zero increment: missing diagnostic"
fi
check_status "seq invalid number" 1 "$BOX" seq abc
check_status "seq out of range" 1 "$BOX" seq 99999999999999999999
check_status "seq missing operand" 2 "$BOX" seq
check_status "seq too many operands" 2 "$BOX" seq 1 2 3 4
check_full_write "seq write error" "$BOX" seq 1 10

# uniq.
printf 'a\na\nb\nc\nc\n' >uniq-input
check_output "uniq default" "a
b
c" "$BOX" uniq uniq-input
check_output "uniq -c" "      2 a
      1 b
      2 c" "$BOX" uniq -c uniq-input
check_output "uniq -d" "a
c" "$BOX" uniq -d uniq-input
check_output "uniq -u" "b" "$BOX" uniq -u uniq-input
check_output "uniq -cd" "      2 a
      2 c" "$BOX" uniq -cd uniq-input
check_output "uniq stdin" "a
b" sh -c "printf 'a\\na\\nb\\n' | '$BOX' uniq"
check_output "uniq empty input" "" sh -c "printf '' | '$BOX' uniq"
check_output "uniq unterminated last line" "a
b" sh -c "printf 'a\\na\\nb' | '$BOX' uniq"
printf 'a\000x\na\000x\nb\n' >uniq-binary
printf 'a\000x\nb\n' >uniq-binary-expected
"$BOX" uniq uniq-binary >uniq-binary-out 2>>"$log"
check_file_equal "uniq binary lines" uniq-binary-expected uniq-binary-out
check_status "uniq conflicting flags" 2 "$BOX" uniq -d -u uniq-input
check_status "uniq unknown option" 2 "$BOX" uniq -x uniq-input
check_status "uniq too many files" 2 "$BOX" uniq uniq-input uniq-binary
check_status "uniq missing file" 1 "$BOX" uniq missing-uniq-file
check_full_write "uniq write error" "$BOX" uniq uniq-input

# find.
mkdir -p find-tree/sub
printf 'x\n' >find-tree/a.txt
printf 'y\n' >find-tree/sub/b.txt
ln -s a.txt find-tree/link
check_contains "find lists the root" "find-tree" "$BOX" find find-tree
check_contains "find -name matches a file" "find-tree/a.txt" "$BOX" find find-tree -name '*.txt'
check_contains "find -name matches a nested file" "find-tree/sub/b.txt" "$BOX" find find-tree -name '*.txt'
check_contains "find -name ? matches" "find-tree/a.txt" "$BOX" find find-tree -name '?.txt'
check_contains "find -type f" "find-tree/a.txt" "$BOX" find find-tree -type f
check_no_line "find -type f skips directories" "find-tree/sub" "$BOX" find find-tree -type f
check_contains "find -type d" "find-tree/sub" "$BOX" find find-tree -type d
check_no_line "find -type d skips files" "find-tree/a.txt" "$BOX" find find-tree -type d
check_contains "find -type l" "find-tree/link" "$BOX" find find-tree -type l
check_status "find missing path" 1 "$BOX" find no-such-tree
check_status "find unknown option" 2 "$BOX" find find-tree -bogus
check_status "find -name missing argument" 2 "$BOX" find find-tree -name
mkdir -p find-tree/linkdir/d2
ln -s linkdir find-tree/dirlink
check_output "find trailing-slash symlink operand descends" "find-tree/dirlink/
find-tree/dirlink/d2" "$BOX" find find-tree/dirlink/
check_output "find does not follow a directory symlink operand" "find-tree/dirlink" "$BOX" find find-tree/dirlink
# Regression for issue #134: a directory swapped for a symlink during the walk.
check_status "find swapped-directory race" 0 "$BUILD/bin/slopbox-find-race-test" "$BOX"

# grep.
printf 'Alpha\nbeta\ngamma Alpha\n' >grep-input
printf 'Alpha\n' >grep-other
check_output "grep matches lines" "Alpha
gamma Alpha" "$BOX" grep Alpha grep-input
check_output "grep -i" "Alpha
gamma Alpha" "$BOX" grep -i alpha grep-input
check_output "grep -n" "1:Alpha
3:gamma Alpha" "$BOX" grep -n Alpha grep-input
check_output "grep -v" "Alpha
gamma Alpha" "$BOX" grep -v beta grep-input
check_output "grep -c" "2" "$BOX" grep -c Alpha grep-input
check_output "grep -l" "grep-input" "$BOX" grep -l Alpha grep-input
check_status "grep -q match" 0 "$BOX" grep -q Alpha grep-input
check_status "grep -q no match" 1 "$BOX" grep -q zzz grep-input
check_output "grep stdin" "y" sh -c "printf 'x\ny\n' | '$BOX' grep y"
check_output "grep multiple files" "grep-input:Alpha
grep-input:gamma Alpha
grep-other:Alpha" "$BOX" grep Alpha grep-input grep-other
check_status "grep no match" 1 "$BOX" grep zzz grep-input
check_status "grep missing file" 2 "$BOX" grep Alpha no-such-file
check_status "grep missing pattern" 2 "$BOX" grep
check_output "grep empty pattern" "Alpha
beta
gamma Alpha" "$BOX" grep '' grep-input
printf '%s\n' '-x' >grep-dash
check_output "grep -- pattern" "-x" "$BOX" grep -- -x grep-dash
check_output "grep -F" "Alpha
gamma Alpha" "$BOX" grep -F Alpha grep-input
printf 'a.b\naxb\n^exec\n' >grep-regex
check_status "grep rejects a regex-looking pattern" 2 "$BOX" grep 'a.b' grep-regex
check_output "grep -F matches a literal dot" "a.b" "$BOX" grep -F 'a.b' grep-regex
check_status "grep rejects an anchor" 2 "$BOX" grep '^exec' grep-regex
check_output "grep -F matches a literal caret" "^exec" "$BOX" grep -F '^exec' grep-regex
check_status "grep rejects a backslash" 2 "$BOX" grep 'a\b' grep-regex
if "$BOX" grep 'a.b' grep-regex 2>grep-regex-err; then
    fail "grep regex rejection: no error status"
elif [ "$?" -eq 2 ] && grep -q 'regular expressions are not supported' grep-regex-err; then
    pass
else
    fail "grep regex rejection: missing diagnostic"
fi
check_status "grep -q succeeds after an earlier file error" 0 "$BOX" grep -q Alpha no-such-file grep-input
check_status "grep -q no match with an error" 2 "$BOX" grep -q zzz no-such-file grep-input

# sort.
printf 'b\na\nc\n' >sort-input
printf '10\n2\n-1\n1.5\n' >sort-numbers
printf 'b\n' >sort-a
printf 'a\n' >sort-b
check_output "sort" "a
b
c" "$BOX" sort sort-input
check_output "sort stdin" "a
b" sh -c "printf 'b\na\n' | '$BOX' sort"
check_output "sort -r" "c
b
a" "$BOX" sort -r sort-input
check_output "sort -n" "-1
1.5
2
10" "$BOX" sort -n sort-numbers
check_output "sort -n -r keeps equal keys in input order" "01
1" sh -c "printf '01\n1\n' | '$BOX' sort -n -r"
check_output "sort -u" "a
b" sh -c "printf 'a\na\nb\n' | '$BOX' sort -u"
check_output "sort multiple files" "a
b" "$BOX" sort sort-a sort-b
check_output "sort unterminated" "a
b" sh -c "printf 'b\na' | '$BOX' sort"
check_status "sort missing file" 1 "$BOX" sort no-such-file
check_status "sort unknown option" 2 "$BOX" sort -x

# ps and kill.
ps_output=$("$BOX" ps 2>>"$log")
ps_status=$?
ps_lines=$(printf '%s\n' "$ps_output" | wc -l)
if [ "$ps_status" -eq 0 ] && [ "$ps_lines" -gt 1 ]; then
    pass
else
    fail "ps lists processes"
fi
check_status "ps -e" 0 "$BOX" ps -e
check_status "ps unknown option" 2 "$BOX" ps -x
# A process that exits between opening and reading /proc/PID/stat is skipped;
# the unit test creates that race deterministically with its own child.
check_status "ps exit-race unit test" 0 "$BUILD/bin/slopbox-ps-race-test"
check_status "kill -0 own shell" 0 "$BOX" kill -0 $$
check_status "kill -s 0 own shell" 0 "$BOX" kill -s 0 $$
check_contains "kill -l" "KILL" "$BOX" kill -l
check_status "kill invalid signal" 2 "$BOX" kill -BOGUS $$
check_status "kill missing pid" 2 "$BOX" kill
check_status "kill invalid pid" 2 "$BOX" kill -0 not-a-pid
check_status "kill nonexistent pid" 1 "$BOX" kill -0 2147483647
check_status "kill -s missing signal" 2 "$BOX" kill -s

# df.
check_contains "df header" "Filesystem" "$BOX" df
check_contains "df root" "/" "$BOX" df /
check_contains "df use percent" "Use%" "$BOX" df /
check_contains "df -h header" "Size" "$BOX" df -h /
check_contains "df -h no path human header" "Filesystem           Size" "$BOX" df -h
check_contains "df -h no path root" "/" "$BOX" df -h
check_not_contains "df -h no path not 1K" "1K-blocks" "$BOX" df -h
check_status "df missing path" 1 "$BOX" df no-such-path
check_status "df unknown option" 2 "$BOX" df -x
check_status "df reports a write error" 1 sh -c "'$BOX' df / >/dev/full"

# mount/umount usage only: the host must not be mounted.
check_status "mount usage" 2 "$BOX" mount
check_status "mount missing target" 2 "$BOX" mount -t tmpfs tmpfs
check_status "mount unknown option" 2 "$BOX" mount -x a b
check_status "mount missing -t argument" 2 "$BOX" mount -t
check_status "umount usage" 2 "$BOX" umount
check_status "umount unknown option" 2 "$BOX" umount -x /

# dmesg usage only: reading the host kernel log needs CAP_SYSLOG.
check_status "dmesg extra argument" 2 "$BOX" dmesg extra
check_status "dmesg unknown option" 2 "$BOX" dmesg -x

# insmod: usage and file errors everywhere; the permission check only where the kernel
# refuses it (not root and no CAP_SYS_MODULE, hostcaps.py), so the host
# kernel is never asked to load anything (D-071, issue #84). QEMU loads a real module.
check_status "insmod without a file" 2 "$BOX" insmod
check_status "insmod of a missing file" 1 "$BOX" insmod "$WORK/no-such-module.ko"
long_param=$(printf '%01100d' 0)
check_status "insmod with over-long parameters" 2 "$BOX" insmod /dev/null "$long_param"
# Only status 0 runs the case. A guard that gives no reason for another status is missing or
# broken, which is a failure, or the case would be skipped everywhere without one.
hostcaps=${HOSTCAPS:-$root/scripts/hostcaps.py}
# ask_guard GUARD: 0 if the kernel refuses to load modules, 1 with the reason in $privilege if
# it may not, 2 if the guard does not say.
ask_guard() {
    privilege=$("$PYTHON" "$1" sys_module 2>>"$log") && return 0
    [ -n "$privilege" ] && return 1
    return 2
}
echo 'raise SystemExit("broken")' > "$WORK/broken-guard.py"
for guard in "$WORK/broken-guard.py" "$WORK/no-such-guard.py"; do
    ask_guard "$guard"
    if [ $? -eq 2 ]; then pass; else fail "$guard is not noticed"; fi
done
ask_guard "$hostcaps"
guarded=$?
if [ "$guarded" -eq 0 ]; then
    printf 'not a module\n' > "$WORK/fake.ko"
    check_status "insmod without privilege" 1 "$BOX" insmod "$WORK/fake.ko"
    if "$BOX" insmod "$WORK/fake.ko" 2>&1 | grep -q "Operation not permitted"; then
        pass
    else
        fail "insmod without privilege reports EPERM"
    fi
elif [ "$guarded" -eq 2 ]; then
    fail "insmod without privilege: $hostcaps does not say whether the kernel refuses modules"
else
    skipped="insmod without privilege ($privilege)"
    echo "slopbox-test: SKIP: $skipped; the host kernel is never asked to load a module"
    echo "SKIP: $skipped" >>"$log"
fi

# sleep: whole seconds only.
check_status "sleep 0" 0 "$BOX" sleep 0
start=$(date +%s)
check_status "sleep 1" 0 "$BOX" sleep 1
end=$(date +%s)
if [ $((end - start)) -ge 1 ] && [ $((end - start)) -le 3 ]; then
    pass
else
    fail "sleep 1 took $((end - start)) s"
fi
check_status "sleep without an operand" 2 "$BOX" sleep
check_status "sleep with two operands" 2 "$BOX" sleep 1 2
check_status "sleep with a fraction" 2 "$BOX" sleep 0.5
check_status "sleep with a sign" 2 "$BOX" sleep -1
check_status "sleep with a suffix" 2 "$BOX" sleep 1s
check_status "sleep over the limit" 2 "$BOX" sleep 100000001
check_status "sleep with a huge number" 2 "$BOX" sleep 99999999999999999999

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: slopbox host commands"
    echo "when: $stamp"
    echo "checks: $checks"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopbox-test: FAIL ($failures of $checks checks); report: $report" >&2
    exit 1
fi
echo "slopbox-test: PASS ($checks checks); report: $report"
exit 0
