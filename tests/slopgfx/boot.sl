# Boot test of slopgfx: the SDK's test image runs it as root in a booted Slopinux (D-240).
# That image has no graphics driver, so nothing can be drawn, unless the kernel has one built
# in. This checks what slopgfx does without a screen: it says what is missing, fails, and
# leaves the text console as it was.
# run-test-gfx in Slopinux/slopinux tests slopgfx on a screen.
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

# refused STATUS MESSAGE COMMAND...
refused() {
    expected=$1
    message=$2
    shift 2
    status=0
    output=$("$@" 2>&1) || status=$?
    [ "$status" -eq "$expected" ] || fail "$* gives status $status, not $expected: $output"
    case "$output" in
        *"$message"*) ;;
        *) fail "$* does not say '$message': $output" ;;
    esac
    # The mode of the kernel's own console, which slopgfx changes only while it draws.
    mode=$(slopgfx mode)
    [ "$mode" = "slopgfx: mode text" ] || fail "after $*: $mode"
}

[ "$(id -u)" = 0 ] || fail "not root"

# With a driver in the kernel, slopgfx must find the screen. Without the device files the
# rest is as on a machine that has none.
if [ -e /dev/fb0 ]; then
    slopgfx info || fail "slopgfx info fails with a framebuffer"
fi
rm -rf /dev/fb0 /dev/dri /dev/input

refused 2 "usage: slopgfx info" slopgfx
refused 2 "usage: slopgfx info" slopgfx --help
# Only an ordinary user may be a window of the desktop.
refused 2 "usage: slopgfx info" slopgfx counter

none="slopgfx: /dev/fb0: No such file or directory"
refused 1 "$none" slopgfx info
refused 1 "$none" slopgfx clear ff0000 --hold 1
refused 1 "$none" slopgfx text Slopinux --scale 2 --hold 1
refused 1 "$none" slopgfx demo

cd /tmp
printf 'P6\n1 1\n255\nabc' >pixel.ppm
refused 1 "$none" slopgfx image pixel.ppm --fit
refused 1 "slopgfx: viewer requires free active tty1" slopgfx view pixel.ppm
printf 'P6\n1 1\n255\nab' >short.ppm
refused 1 "slopgfx: truncated PPM pixel data" slopgfx image short.ppm

# These first take the console over and start a process that looks for the devices.
desktop="slopgfx: desktop requires free active tty1"
refused 1 "$desktop" slopgfx desktop
refused 1 "$desktop" slopgfx desktop --kms terminal
refused 1 "$desktop" slopgfx desktop --live terminal
refused 1 "$desktop" slopgfx bench
refused 1 "$desktop" slopgfx login
refused 1 "no compatible keyboard found" slopgfx login

# slopui works only in a script that the desktop started.
ln -s /bin/slopgfx slopui
PATH=/tmp:$PATH
refused 1 "slopui: denied" slopui inspect
