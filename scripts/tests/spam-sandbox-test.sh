#!/bin/sh
# Stage 8 #11 part 1 (D-112): the build sandbox's host suite. Specification checks and
# 12,000 generated cases always run. Real sandbox runs need user namespaces: they run
# where an ordinary user may create them (the test VM) and print SKIP with the reason
# elsewhere (for example a container whose seccomp profile refuses them); as root the
# uid-0 refusal is tested. A sandbox only changes its own private namespaces; every
# file it may write is under build/.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/spam-sandbox-$stamp.txt"
log="$LOGS/spam-sandbox-$stamp.log"
mkdir -p "$REPORTS" "$LOGS" || exit 1

dir="$BUILD/test/spam-sandbox"
rm -rf "$dir"
mkdir -p "$dir/bin" "$dir/src" "$dir/build" "$dir/open-build" || exit 1
chmod 0755 "$dir" "$dir/bin" "$dir/src" "$dir/open-build" || exit 1
# The build area must be the caller's own mode-0700 directory (D-112); open-build is
# the refused 0755 case, link-build a symbolic link to it.
chmod 0700 "$dir/build" || exit 1
ln -s build "$dir/link-build" || exit 1
for file in slopsh slopbox sandbox-probe; do
    cp "$BIN/$file" "$dir/bin/$file" || exit 1
done
for command in cat echo env kill ln ls sleep; do
    ln -s slopbox "$dir/bin/$command" || exit 1
done
printf 'input data\n' >"$dir/src/input.txt" || exit 1
printf 'secret\n' >"$dir/secret" || exit 1

result=FAIL
( (ulimit -c 0; timeout 300 "$BIN/spam-sandbox-test" "$dir") </dev/null >"$log" 2>&1
  inner=$?
  exit "$inner" ) 2>>"$log"
status=$?
echo "exit status: $status" >>"$log"
if [ "$status" -eq 0 ] && grep -q '^spam-sandbox-test: PASS (' "$log" && ! grep -q 'FAIL' "$log"; then
    result=PASS
fi

summary=$(grep '^spam-sandbox-test: \(PASS\|FAIL\) (' "$log" | tail -n 1)
{
    echo "test: spam-sandbox (Stage 8 #11 part 1: build sandbox specification and host runs)"
    echo "when: $stamp"
    echo "user: $(id -u)"
    echo "result: $result"
    echo "summary: ${summary:-none}"
    grep 'SKIP' "$log"
    echo "log: $log"
} >"$report"

if [ "$result" != PASS ]; then
    sed 's/^/    /' "$log" >&2
    echo "spam-sandbox: FAIL; report: $report" >&2
    exit 1
fi
grep 'SKIP\|generated' "$log"
echo "$summary; report: $report"
exit 0
