# Boot test of spam: the SDK's test image runs it as root in a booted Slopinux (D-240). It has
# what the package needs of the base system: keys, a repository, and the system scope in
# /var/lib/spam. spam's own images install and build packages.
set -eu
umask 022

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

mkdir -p /tmp/keys
chmod 700 /tmp/keys
for role in root timestamp snapshot targets; do
    spam key generate /tmp/keys/$role
    set -- "$@" --role-key "$role=/tmp/keys/$role.pub" --signing-key "/tmp/keys/$role" \
        --expires "$role=2099-01-01T00:00:00Z"
done
contains stat "$(stat /tmp/keys/root)" 0600
created="$(spam repo create /tmp/repo --name test "$@" --json)"
digest="${created#*root_sha256\":\"}"
digest="${digest%%\"*}"
[ "${#digest}" = 64 ] || fail "repo create does not give the root's SHA-256: $created"

if spam repo add test /tmp/repo --root-sha256 "${digest#?}0"; then
    fail "a repository with another root was added"
fi
spam repo add test /tmp/repo --root-sha256 "$digest"
contains "repo list" "$(spam repo list)" /tmp/repo
spam update
if spam install nothing; then
    fail "a package that is in no repository was installed"
fi
spam profile create work
contains "profile list" "$(spam profile list)" work
[ -d /var/lib/spam/profiles ] || fail "root's state is not in /var/lib/spam"
contains check "$(spam check)" PASS

mkdir -p /tmp/tree/payload
if spam package /tmp/tree --sign-key /tmp/keys/targets --output /tmp; then
    fail "spam package ran as root"
fi
