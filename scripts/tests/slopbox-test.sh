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
BOX=$BUILD/bin/slopbox
WORK=$BUILD/test/slopbox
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
printf 'x\ny\n' >echo-expected
"$BOX" echo -e 'x\ny' >echo-actual 2>>"$log"
check_file_equal "echo exact" echo-expected echo-actual

# Symlink dispatch.
ln -s "$BOX" echo
check_output "symlink dispatch" "hi" ./echo hi
check_status "unknown command" 2 "$BOX" definitely-not-a-command
check_status "help" 0 "$BOX" --help

# cat, binary safe.
cp "$BOX" binary-source
"$BOX" cat binary-source >binary-copy 2>>"$log"
check_file_equal "cat binary" binary-source binary-copy
check_output "cat stdin" "from-stdin" sh -c "printf from-stdin | '$BOX' cat"
check_status "cat missing" 1 "$BOX" cat does-not-exist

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
check_output "wc -l" "2" "$BOX" wc -l words
check_output "wc -w" "3" "$BOX" wc -w words
check_output "wc -c" "14" "$BOX" wc -c words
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
check_contains "id -u" "$(id -u)" "$BOX" id -u
if [ "$(id -u)" = 0 ]; then who=root; else who=$(id -u); fi
check_output "whoami" "$who" "$BOX" whoami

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
