#!/bin/slopsh
# slopsh-version: 1
# Run by root in run-test-stage6-packages, from the disk with SPAM and the repository.
# Each session is a login as alice, whose password is $1, and the passwd she then finds.
# stage6-packages-boot-test.py judges the output between the "== NAME" lines.
system() { /mnt/spam --system "$@" || echo "spam $1: exit status $?"; }
session() {
    echo "== $3"
    system current slopuser
    stat /bin/passwd
    grep -F alice: /etc/shadow
    printf '%s\n' "$1" 'command -v passwd login' passwd "$1" "$2" "$2" exit | /bin/login alice
    grep -F alice: /etc/shadow
}

echo "== prepare"
system repo add test /mnt/repository --root-sha256 "$(cat /mnt/root-sha256)"
system install slopuser@1.0.0
session secret first installed
system upgrade slopuser
session first second updated
system rollback
session second third "rolled back"
system install passwd-in-bin
session third fourth "in bin"
echo "== end"
slopctl poweroff
