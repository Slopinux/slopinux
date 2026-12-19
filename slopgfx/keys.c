/* Linux evdev codes, US layout. Pack up to four bytes in wire order. */
#include "terminal.h"

unsigned term_key(unsigned code, int shift, int ctrl, uint32_t *bytes)
{
    static const char normal[] = "\0\0""1234567890-=\177\tqwertyuiop[]\r\0"
                                 "asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
    static const char upper[] = "\0\0!@#$%^&*()_+\177\tQWERTYUIOP{}\r\0"
                                "ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    static const char *const special[] = {
        "\033[H", "\033[A", "\033[5~", "\033[D", "\033[C",
        "\033[F", "\033[B", "\033[6~", "\033[2~", "\033[3~"
    };
    *bytes = 0;
    if (code >= 102 && code-102 < sizeof special/sizeof special[0]) {
        const char *s = special[code-102];
        unsigned i = 0;
        for (; s[i]; i++)
            *bytes |= (uint32_t)s[i] << (8*i);
        return i;
    }
    if (code == 96)
        code = 28;
    if (code >= sizeof normal-1 || !normal[code])
        return 0;
    unsigned c = shift ? upper[code] : normal[code];
    if (ctrl) {
        if (c >= 'a' && c <= 'z')
            c -= 32;
        if (c == ' ')
            c = '@';
        if (c < '@' || c > '_')
            return 0;
        c &= 31;
    }
    *bytes = c;
    return 1;
}
