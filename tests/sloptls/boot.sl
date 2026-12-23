# Boot test of sloptls: the SDK's test image runs it as root in a booted Slopinux (D-240). The
# host suites run the same program, so it shows only that the library works there too.
set -eu

result=$(sloptls-test)
case "$result" in
    *FAIL*) echo "$result"; exit 1 ;;
    *"sloptls-test: PASS ("*) ;;
    *) echo "boot.sl: sloptls-test does not say that it passed"; exit 1 ;;
esac
