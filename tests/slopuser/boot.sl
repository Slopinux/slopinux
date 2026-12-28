# Boot test of slopuser: the SDK's test image runs it as root in a booted Slopinux (D-240). It has what
# the host suites may not do: the released programs work on the real /etc as root, a user logs in, and
# passwd is set-user-ID root. The console login itself, with getty, is tested in Slopinux/slopinux.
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

# is FILE MODE UID GID: a file, or a directory, with exactly these.
is() {
    said=$(stat "$1") || fail "there is no $1"
    contains "stat $1" "$said" "Mode: ($2)"
    contains "stat $1" "$said" "Uid: $3 Gid: $4
"
}

# checked NAME PASSWORD STATUS ANSWER: login-verify ends with STATUS and answers ANSWER, in hexadecimal.
checked() {
    status=0
    printf '%s\000%s\000' "$1" "$2" | login-verify >/tmp/answer || status=$?
    answer=$(xxd -p /tmp/answer)
    [ "$status:$answer" = "$3:$4" ] || fail "login-verify for $1 with '$2': status $status, answer '$answer'"
}

accepted=e8030000e8030000
refused=0000000000000000

# The image has no shadow file. Without one, nobody may log in and nothing may be added.
if slopuser add alice; then
    fail "slopuser added a user without a shadow file"
fi
echo 'root:!:20000:0:99999:7:::' >/etc/shadow
mkdir /home

# Nothing is done with a shadow file that others can read (D-076).
chmod 644 /etc/shadow
if slopuser check; then
    fail "slopuser check accepts a shadow file that everybody can read"
fi
chmod 600 /etc/shadow
slopuser check

# A new user has a home of its own and no password.
contains "slopuser add" "$(slopuser add alice)" "added alice (uid 1000, gid 1000)"
is /etc/passwd 0644 0 0
is /etc/group 0644 0 0
is /etc/shadow 0600 0 0
is /home/alice 0700 1000 1000
contains "a new user" "$(cat /etc/shadow)" "
alice:!:"
checked alice "" 1 "$refused"

printf 'first secret\nfirst secret\n' | slopuser passwd alice
is /etc/shadow 0600 0 0
if grep -q -F 'first secret' /etc/shadow; then
    fail "the password is in /etc/shadow"
fi
checked alice "first secret" 0 "$accepted"
checked alice "wrong secret" 1 "$refused"
checked nobody-here "first secret" 1 "$refused"

# The modes and the owner of an image (D-048). The user may do only what they allow.
is /bin/passwd 0755 0 0
chmod 4755 /bin/passwd
cat >/tmp/session.sl <<'END'
id
pwd
echo "HOME=$HOME USER=$USER"
cat /etc/shadow || echo "shadow: refused"
slopuser lock root || echo "slopuser: status $?"
echo "login-verify: $(printf 'alice\000first secret\000' | login-verify | wc -c) bytes"
printf 'first secret\nx\nx\n' | passwd root || echo "passwd root: status $?"
printf 'wrong secret\nsecond secret\nsecond secret\n' | passwd || echo "passwd, wrong: status $?"
printf 'first secret\nsecond secret\nsecond secret\n' | passwd && echo "passwd: changed"
END
if said=$({ echo "wrong secret"; cat /tmp/session.sl; } | login alice 2>&1); then
    fail "login accepts a wrong password: $said"
fi
contains login "$said" "Login incorrect"
said=$({ echo "first secret"; cat /tmp/session.sl; } | login alice 2>&1) || fail "the session: $said"
contains session "$said" "uid=1000(alice) gid=1000(alice)"
contains session "$said" "/home/alice
HOME=/home/alice USER=alice"
contains session "$said" "shadow: refused"
contains session "$said" "slopuser: must be run as root
slopuser: status 1"
contains session "$said" "login-verify: only a login program running as root can use this"
contains session "$said" "login-verify: 0 bytes"
contains session "$said" "only root may change another user's password"
contains session "$said" "passwd root: status 1"
contains session "$said" "passwd: authentication failure
passwd, wrong: status 1"
contains session "$said" "passwd: changed"
is /etc/shadow 0600 0 0
is /etc/.slopuser.attempts 0600 0 0
contains "root's entry" "$(cat /etc/shadow)" "root:!:20000:"
checked alice "first secret" 1 "$refused"
checked alice "second secret" 0 "$accepted"

# A locked user is refused with the right password.
slopuser lock alice
checked alice "second secret" 1 "$refused"
slopuser unlock alice
checked alice "second secret" 0 "$accepted"

# On something that is no terminal, getty does nothing.
status=0
said=$(getty </dev/null 2>&1) || status=$?
[ "$status" = 1 ] || fail "getty without a terminal: status $status"
contains getty "$said" "getty: stdin is not a terminal"

# The user's group is deleted by itself.
slopuser del alice
slopuser groupdel alice
for file in passwd group shadow; do
    if grep -q -F 'alice:' "/etc/$file"; then
        fail "alice is still in /etc/$file"
    fi
done
checked alice "second secret" 1 "$refused"
# Alice's directory is still there. The next user must not get her ID and with it the directory (#586).
contains "slopuser add" "$(slopuser add bob)" "added bob (uid 1001, gid 1001)"
is /home/alice 0700 1000 1000
is /home/bob 0700 1001 1001
is /etc/.slopuser.ids 0600 0 0
slopuser check
for file in /etc/*.tmp* /etc/.slopuser.intent*; do
    [ ! -e "$file" ] || fail "$file is left"
done
