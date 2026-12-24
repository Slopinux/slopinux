# Boot test of slopbox: the SDK's test image runs it as root in a booted Slopinux (D-240). It
# has what the host suite cannot do: mounts, the kernel's log, a refused module, and commands
# that slopsh starts through the links in /bin.
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

contains() {
    case "$2" in
        *"$3"*) ;;
        *) fail "$1 does not say '$3': $2" ;;
    esac
}

lacks() {
    case "$2" in
        *"$3"*) fail "$1 says '$3': $2" ;;
    esac
}

[ "$(readlink /bin/ls)" = slopbox ] || fail "/bin/ls is not a link to slopbox"
contains uname "$(uname -a)" Linux
contains id "$(id)" "uid=0(root)"
[ "$(whoami)" = root ] || fail "whoami does not say root"
contains ls "$(ls /etc/slop/services/available)" test.conf
contains find "$(find /etc/slop -name '*.conf' -type f)" /etc/slop/services/available/test.conf
contains cat "$(cat /etc/slop/services/available/test.conf)" "exec"

mkdir -p /tmp/work/a
cd /tmp/work
printf '10\n2\n1\n' >numbers
[ "$(sort -n numbers | head -n 1)" = 1 ] || fail "sort -n does not begin with 1"
cp numbers a/copy
mv a/copy a/moved
[ "$(grep -c 1 a/moved)" = 2 ] || fail "grep -c does not count 2 lines"
chown 1000:1000 a/moved
contains stat "$(stat a/moved)" 1000
rm -r a
[ ! -e a ] || fail "rm -r left a directory"

contains ps "$(ps)" sloplogd
kill -0 $$ || fail "kill -0 does not find this shell"
sleep 1000 &
kill -TERM $!
wait $! && fail "a killed sleep ended with status 0"

mkdir mnt
for options in exec,relatime,mode=755 strictatime,mode=755; do
    mount -t tmpfs -o "$options" tmpfs /tmp/work/mnt
    mounted=$(grep " /tmp/work/mnt " /proc/mounts)
    contains mounts "$mounted" "tmpfs /tmp/work/mnt tmpfs"
    contains mounts "$mounted" mode=755
    # The kernel's own choice is relatime.
    case "$options" in
        strictatime*) lacks mounts "$mounted" relatime ;;
        *) contains mounts "$mounted" relatime ;;
    esac
    contains df "$(df /tmp/work/mnt)" /tmp/work/mnt
    touch mnt/inside
    umount /tmp/work/mnt
    [ ! -e mnt/inside ] || fail "umount left the mount"
done
rmdir mnt

log=$(dmesg)
contains dmesg "$log" "Linux version"
case "$log" in *"<6>"*) fail "dmesg prints priorities" ;; esac

status=0
insmod numbers || status=$?
[ "$status" -eq 1 ] || fail "insmod of a file that is no module gives status $status, not 1"
