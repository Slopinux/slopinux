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
# refuses it (not root and no CAP_SYS_MODULE, scripts/tests/hostcaps.py), so the host
# kernel is never asked to load anything (D-071, issue #84). QEMU loads a real module.
check_status "insmod without a file" 2 "$BOX" insmod
check_status "insmod of a missing file" 1 "$BOX" insmod "$WORK/no-such-module.ko"
long_param=$(printf '%01100d' 0)
check_status "insmod with over-long parameters" 2 "$BOX" insmod /dev/null "$long_param"
# Any status but 0 (privileged, or the guard itself could not run) skips the case.
if privilege=$("$PYTHON" "$root/scripts/tests/hostcaps.py" sys_module 2>>"$log"); then
    printf 'not a module\n' > "$WORK/fake.ko"
    check_status "insmod without privilege" 1 "$BOX" insmod "$WORK/fake.ko"
    if "$BOX" insmod "$WORK/fake.ko" 2>&1 | grep -q "Operation not permitted"; then
        pass
    else
        fail "insmod without privilege reports EPERM"
    fi
else
    skipped="insmod without privilege (${privilege:-the privilege check did not run})"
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
