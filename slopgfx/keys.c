/* Linux evdev codes, US layout with Polish AltGr letters. */
#include "terminal.h"

unsigned term_key(unsigned code, unsigned mods, uint32_t *bytes)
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
    unsigned c = (mods & SHIFT_MASK) ? upper[code] : normal[code];
    if (mods & CTRL_MASK) {
        if (c >= 'a' && c <= 'z')
            c -= 32;
        if (c == ' ')
            c = '@';
        if (c < '@' || c > '_')
            return 0;
        c &= 31;
    } else if (mods & ALTGR) {
        static const char keys[] = "acelnosxzACELNOSXZ";
        static const unsigned char letters[] = "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ";
        for (unsigned i = 0; i < sizeof keys-1; i++)
            if (c == (unsigned)keys[i]) {
                *bytes = letters[2*i] | (letters[2*i+1] << 8);
                return 2;
            }
    }
    *bytes = c;
    return 1;
}
