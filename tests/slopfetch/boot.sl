# Boot test of slopfetch: the SDK's test image runs it as root in a booted Slopinux (D-240).
set -e

info=$(slopfetch --no-color --no-logo)
echo "$info"
for line in "OS: Slopinux" "Kernel: $(uname -r)" "Shell: /bin/slopsh" "User: root"; do
    case "$info" in
        *"$line"*) ;;
        *) echo "boot.sl: slopfetch does not say '$line'"; exit 1 ;;
    esac
done

status=0
slopfetch --not-an-option || status=$?
if [ "$status" -ne 2 ]; then
    echo "boot.sl: an unknown option gives status $status, not 2"
    exit 1
fi
