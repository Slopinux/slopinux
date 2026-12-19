/*
 * base64: encode and decode base64 data. Encoding wraps at 76 columns;
 * decoding ignores ASCII whitespace, accepts missing final padding and rejects
 * malformed input in any later position.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static const char base64_alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

struct encode_state {
    unsigned char carry[3];
    size_t carry_length;
    unsigned long long column;
    int emitted;
};

struct decode_state {
    int group[4];
    size_t count;
    int finished;
};

static int base64_value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

static int put_encoded(FILE *out, char c, struct encode_state *state)
{
    if (fputc(c, out) == EOF)
        return -1;
    state->column++;
    state->emitted = 1;
    if (state->column == 76) {
        if (fputc('\n', out) == EOF)
            return -1;
        state->column = 0;
    }
    return 0;
}

static int emit_group(FILE *out, const unsigned char *bytes, size_t length,
                      struct encode_state *state)
{
    unsigned char first = bytes[0];
    unsigned char second = length > 1 ? bytes[1] : 0;
    unsigned char third = length > 2 ? bytes[2] : 0;
    char chars[4];

    chars[0] = base64_alphabet[first >> 2];
    chars[1] = base64_alphabet[((first & 0x03) << 4) | (second >> 4)];
    chars[2] = length > 1 ?
        base64_alphabet[((second & 0x0f) << 2) | (third >> 6)] : '=';
    chars[3] = length > 2 ? base64_alphabet[third & 0x3f] : '=';
    for (size_t i = 0; i < 4; i++) {
        if (put_encoded(out, chars[i], state) != 0) {
            box_write_error();
            return -1;
        }
    }
    return 0;
}

static int encode_stream(FILE *in, FILE *out, const char *label,
                         struct encode_state *state, int *stop)
{
    unsigned char buffer[8192];

    for (;;) {
        size_t got = fread(buffer, 1, sizeof buffer, in);
        size_t i;

        if (got == 0)
            break;
        for (i = 0; i < got; i++) {
            state->carry[state->carry_length++] = buffer[i];
            if (state->carry_length == 3) {
                if (emit_group(out, state->carry, 3, state) != 0) {
                    *stop = 1;
                    return -1;
                }
                state->carry_length = 0;
            }
        }
    }
    if (ferror(in)) {
        box_perror(label);
        return -1;
    }
    return 0;
}

static int finish_encode(FILE *out, struct encode_state *state)
{
    if (state->carry_length > 0) {
        if (emit_group(out, state->carry, state->carry_length, state) != 0)
            return -1;
        state->carry_length = 0;
    }
    if (state->emitted && state->column != 0) {
        if (fputc('\n', out) == EOF) {
            box_write_error();
            return -1;
        }
        state->column = 0;
    }
    return 0;
}

static int emit_decoded(FILE *out, unsigned char byte)
{
    if (fputc(byte, out) == EOF) {
        box_write_error();
        return -1;
    }
    return 0;
}

static int decode_group(FILE *out, struct decode_state *state)
{
    const int *g = state->group;

    if (g[0] < 0 || g[1] < 0)
        return -1;
    if (g[2] < 0) {
        if (g[3] >= 0)
            return -1;
        if (emit_decoded(out, (unsigned char)((g[0] << 2) | (g[1] >> 4))) != 0)
            return -2;
        state->finished = 1;
    } else if (g[3] < 0) {
        if (emit_decoded(out, (unsigned char)((g[0] << 2) | (g[1] >> 4))) != 0 ||
            emit_decoded(out, (unsigned char)(((g[1] & 0x0f) << 4) |
                                             (g[2] >> 2))) != 0)
            return -2;
        state->finished = 1;
    } else {
        if (emit_decoded(out, (unsigned char)((g[0] << 2) | (g[1] >> 4))) != 0 ||
            emit_decoded(out, (unsigned char)(((g[1] & 0x0f) << 4) |
                                             (g[2] >> 2))) != 0 ||
            emit_decoded(out, (unsigned char)(((g[2] & 0x03) << 6) |
                                             g[3])) != 0)
            return -2;
    }
    state->count = 0;
    return 0;
}

/* 0: ok, -1: invalid input, -2: write error */
static int decode_char(FILE *out, struct decode_state *state, unsigned char c)
{
    int value;

    if (isspace(c))
        return 0;
    if (state->finished)
        return -1;
    if (c == '=') {
        if (state->count < 2)
            return -1;
        value = -1;
    } else {
        value = base64_value(c);
        if (value < 0)
            return -1;
    }
    state->group[state->count++] = value;
    if (state->count == 4)
        return decode_group(out, state);
    return 0;
}

static int decode_stream(FILE *in, FILE *out, const char *label,
                         struct decode_state *state, int *stop)
{
    unsigned char buffer[8192];

    for (;;) {
        size_t got = fread(buffer, 1, sizeof buffer, in);

        if (got == 0)
            break;
        for (size_t i = 0; i < got; i++) {
            int status = decode_char(out, state, buffer[i]);

            if (status == -2) {
                *stop = 1;
                return -1;
            }
            if (status != 0) {
                box_error("invalid input");
                *stop = 1;
                return -1;
            }
        }
    }
    if (ferror(in)) {
        box_perror(label);
        return -1;
    }
    return 0;
}

static int finish_decode(FILE *out, struct decode_state *state)
{
    if (state->count == 0)
        return 0;
    if (state->count == 1)
        return -1;
    if (state->count == 2) {
        if (state->group[0] < 0 || state->group[1] < 0)
            return -1;
        return emit_decoded(out,
                            (unsigned char)((state->group[0] << 2) |
                                            (state->group[1] >> 4))) != 0 ? -2 : 0;
    }
    if (state->count == 3) {
        const int *g = state->group;

        if (g[0] < 0 || g[1] < 0 || g[2] < 0)
            return -1;
        if (emit_decoded(out, (unsigned char)((g[0] << 2) | (g[1] >> 4))) != 0 ||
            emit_decoded(out, (unsigned char)(((g[1] & 0x0f) << 4) |
                                             (g[2] >> 2))) != 0)
            return -2;
    }
    return 0;
}

int cmd_base64(int argc, char **argv)
{
    int decode = 0;
    int first = 1;
    int result = 0;
    int stop = 0;
    struct encode_state encode = { { 0, 0, 0 }, 0, 0, 0 };
    struct decode_state decoder = { { 0, 0, 0, 0 }, 0, 0 };

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        if (strcmp(argv[first], "--") == 0) {
            first++;
            break;
        }
        if (strcmp(argv[first], "-d") == 0) {
            decode = 1;
            first++;
        } else {
            return box_usage("[-d] [FILE...]");
        }
    }
    if (first == argc) {
        static char *dash[] = { (char *)"base64", (char *)"-" };

        argv = dash;
        argc = 2;
        first = 1;
    }
    for (int i = first; i < argc && !stop; i++) {
        FILE *in;
        int close_it;

        in = box_open_input(argv[i], &close_it);
        if (in == NULL) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        if (decode) {
            if (decode_stream(in, stdout, argv[i], &decoder, &stop) != 0)
                result = 1;
        } else {
            if (encode_stream(in, stdout, argv[i], &encode, &stop) != 0)
                result = 1;
        }
        if (close_it && fclose(in) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    if (!stop) {
        if (decode) {
            int status = finish_decode(stdout, &decoder);

            if (status == -1) {
                box_error("invalid input");
                result = 1;
            } else if (status == -2) {
                result = 1;
            }
        } else if (finish_encode(stdout, &encode) != 0) {
            result = 1;
        }
    }
    return result;
}
