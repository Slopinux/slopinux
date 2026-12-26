# Boot test of slopcc: the SDK's test image runs it as root in a booted Slopinux (D-240). The
# five tools make a small C library and a program there and run it, with nothing else: step by
# step, and with cc, which finds the library in the directory above its own.
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

mkdir -p /include /lib /tmp/work
cd /tmp/work

cat >/include/tiny.h <<'EOF'
long tiny_write(int fd, const void *data, unsigned long size);
void tiny_print(const char *text);
EOF
cat >start.S <<'EOF'
#define SYS_exit 60
    .text
    .globl _start
_start:
    xorl %ebp, %ebp
    call main
    movl %eax, %edi
    movl $SYS_exit, %eax
    syscall
    .globl tiny_write
tiny_write:
    movl $1, %eax
    syscall
    ret
    .section .note.GNU-stack,"",@progbits
EOF
cat >print.c <<'EOF'
#include <tiny.h>
void tiny_print(const char *text)
{
    unsigned long size = 0;
    while (text[size])
        size++;
    tiny_write(1, text, size);
}
EOF
cat >main.c <<'EOF'
#include <tiny.h>
static double half(double x) { return x / 2; }
int main(void)
{
    char text[] = "made in Slopinux: 0\n";
    for (int i = 0; i < 7; i++)
        text[18]++;
    tiny_print(text);
    return (int)half(25.0);
}
EOF

slopcc -E -P -o start.s start.S
slopas -o /lib/start.o start.s
slopcc -c -I/include -o print.o print.c
sloparc rcs /lib/libsloplibc.a print.o
slopcc -S -I/include -o main.s main.c
slopas -o main.o main.s
slopld -static -o steps main.o /lib/start.o /lib/libsloplibc.a
cc -o once main.c

for program in steps once; do
    status=0
    text=$(./$program) || status=$?
    [ "$text" = "made in Slopinux: 7" ] || fail "$program prints '$text'"
    [ "$status" -eq 12 ] || fail "$program ends with status $status, not 12"
done

echo 'int main(void) { return x; }' >wrong.c
status=0
text=$(cc -o wrong wrong.c 2>&1) || status=$?
[ "$status" -eq 1 ] || fail "cc of a wrong program ends with status $status, not 1"
case "$text" in *"wrong.c:1: error:"*) ;; *) fail "cc of a wrong program says: $text" ;; esac
[ ! -e wrong ] || fail "cc made a wrong program"
