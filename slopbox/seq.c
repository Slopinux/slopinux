/*
 * seq: print a sequence of signed 64-bit integers, one per line.
 * Forms: seq LAST, seq FIRST LAST, seq FIRST INCREMENT LAST.
 */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static int parse_number(const char *text, long long *value)
{
    if (box_parse_number(text, value) != 0) {
        if (errno == ERANGE)
            box_error("%s: number out of range", text);
        else
            box_error("%s: invalid number", text);
        return -1;
    }
    return 0;
}

static int emit_value(long long value)
{
    if (printf("%lld\n", value) < 0) {
        box_write_error();
        return -1;
    }
    return 0;
}

int cmd_seq(int argc, char **argv)
{
    long long first = 1;
    long long step = 1;
    long long last;
    long long value;

    if (argc < 2 || argc > 4)
        return box_usage("[FIRST [INCREMENT]] LAST");
    if (argc == 2) {
        if (parse_number(argv[1], &last) != 0)
            return 1;
    } else if (argc == 3) {
        if (parse_number(argv[1], &first) != 0 ||
            parse_number(argv[2], &last) != 0)
            return 1;
    } else {
        if (parse_number(argv[1], &first) != 0 ||
            parse_number(argv[2], &step) != 0 ||
            parse_number(argv[3], &last) != 0)
            return 1;
        if (step == 0) {
            box_error("increment must not be zero");
            return 1;
        }
    }
    value = first;
    if (step > 0) {
        while (value <= last) {
            if (emit_value(value) != 0)
                return 1;
            if (value > INT64_MAX - step)
                break;
            value += step;
        }
    } else {
        unsigned long long magnitude =
            (unsigned long long)(-(step + 1)) + 1ULL;

        while (value >= last) {
            unsigned long long distance =
                (unsigned long long)value - (unsigned long long)INT64_MIN;

            if (emit_value(value) != 0)
                return 1;
            if (distance < magnitude)
                break;
            value += step;
        }
    }
    return 0;
}
