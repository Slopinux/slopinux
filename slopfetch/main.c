/*
 * slopfetch: a small, original system-information tool for Slopinux. It is not a
 * clone of neofetch or fastfetch: the logo and layout are this project's, and it
 * starts no external command. The default is colored only on a terminal and
 * when NO_COLOR is unset or empty; --color forces color for a pager or
 * screenshot and --no-color makes the output stable for tests and scripts.
 */
#include "info.h"
#include "logo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define VERSION "0.1.2"

struct field {
    const char *label;
    const char *value;
};

static void usage(FILE *stream)
{
    (void)fprintf(stream,
                  "usage: slopfetch [--color|--no-color] [--no-logo] [--help] [--version]\n"
                  "Prints Slopinux system information and an original slop-bowl logo.\n"
                  "  --color       use ANSI colors even when stdout is not a terminal\n"
                  "  --no-color    never use ANSI colors\n"
                  "  --no-logo     print only the information lines\n"
                  "  --help, -h    show this help\n"
                  "  --version     show the version\n");
}

static int color_enabled(int mode)
{
    const char *no_color;

    if (mode > 0)
        return 1;
    if (mode < 0)
        return 0;
    no_color = getenv("NO_COLOR");
    if (no_color != NULL && no_color[0] != '\0')
        return 0;
    return isatty(1);
}

static size_t logo_width(void)
{
    size_t width = 0;
    size_t index;

    for (index = 0; index < SLOPFETCH_LOGO_LINES; index++)
    {
        size_t length = strlen(slopfetch_logo[index]);

        if (length > width)
            width = length;
    }
    return width;
}

static void print_text(const char *text, const char *color, int colored)
{
    if (colored)
        (void)printf("\033[%sm%s\033[0m", color, text);
    else
        (void)fputs(text, stdout);
}

static int print_fetch(const struct fetch_info *info, int colored, int show_logo)
{
    const struct field fields[] = {
        {"OS", info->os},
        {"Host", info->host},
        {"Kernel", info->kernel},
        {"Uptime", info->uptime},
        {"Packages", info->packages},
        {"Shell", info->shell},
        {"User", info->user},
        {"Memory", info->memory},
        {"CPU", info->cpu},
        {"Disk", info->disk},
        {"Terminal", info->terminal},
    };
    size_t field_count = sizeof fields / sizeof fields[0];
    size_t width = logo_width();
    size_t rows = show_logo && field_count < SLOPFETCH_LOGO_LINES
                      ? SLOPFETCH_LOGO_LINES
                      : field_count;
    size_t row;

    for (row = 0; row < rows; row++)
    {
        if (show_logo)
        {
            const char *logo = row < SLOPFETCH_LOGO_LINES ? slopfetch_logo[row] : "";
            size_t column;

            if (logo[0] != '\0')
                print_text(logo, "1;36", colored);
            for (column = strlen(logo); column < width; column++)
                (void)putchar(' ');
            (void)fputs("  ", stdout);
        }
        if (row < field_count)
        {
            print_text(fields[row].label, "1;37", colored);
            (void)fputs(": ", stdout);
            (void)fputs(fields[row].value, stdout);
        }
        (void)putchar('\n');
    }
    return ferror(stdout) ? 1 : 0;
}

int main(int argc, char **argv)
{
    struct fetch_info info;
    int color = 0;
    int show_logo = 1;
    int index;

    for (index = 1; index < argc; index++)
    {
        if (strcmp(argv[index], "--help") == 0 || strcmp(argv[index], "-h") == 0)
        {
            usage(stdout);
            return ferror(stdout) ? 1 : 0;
        }
        else if (strcmp(argv[index], "--version") == 0)
        {
            (void)printf("slopfetch %s\n", VERSION);
            return ferror(stdout) ? 1 : 0;
        }
        else if (strcmp(argv[index], "--color") == 0)
            color = 1;
        else if (strcmp(argv[index], "--no-color") == 0)
            color = -1;
        else if (strcmp(argv[index], "--no-logo") == 0)
            show_logo = 0;
        else
        {
            (void)fprintf(stderr, "slopfetch: unknown option %s\n", argv[index]);
            usage(stderr);
            return 2;
        }
    }
    fetch_info_collect(&info);
    return print_fetch(&info, color_enabled(color), show_logo);
}
