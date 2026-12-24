# Boot test of slopcrypto: the SDK's test image runs it as root in a booted Slopinux (D-240). The
# host suites run the same programs, so it shows only that the library works there too.
set -eu

for program in slopcrypto-test slopcrypto-rust-test; do
    result=$($program)
    case "$result" in
        *FAIL*) echo "$result"; exit 1 ;;
        *"$program: PASS"*) ;;
        *) echo "boot.sl: $program does not say that it passed"; exit 1 ;;
    esac
done
