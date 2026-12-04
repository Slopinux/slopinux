#include "editor.h"

#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { COMPLETE_NAME = 256, COMPLETE_PATH = 4096 };

struct matches {
    char name[COMPLETE_NAME];
    size_t common;
    int found, multiple, directory;
};

static void match(struct matches *matches, const char *name, int directory)
{
    if (!matches->found) {
        strcpy(matches->name, name);
        matches->common = strlen(name);
        matches->found = 1;
        matches->directory = directory;
    } else if (strcmp(matches->name, name) != 0) {
        matches->multiple = 1;
        size_t i = 0;
        while (i < matches->common && matches->name[i] == name[i])
            i++;
        matches->common = i;
    }
}

static int literal_byte(unsigned char byte)
{
    return byte >= ' ' && byte != 127;
}

static int usable_name(const char *name, const char *prefix, size_t length)
{
    if ((name[0] == '.' && prefix[0] != '.') || strcmp(name, ".") == 0 ||
        strcmp(name, "..") == 0 || strncmp(name, prefix, length) != 0)
        return 0;
    for (; *name != '\0'; name++) {
        if (!literal_byte((unsigned char)*name))
            return 0;
    }
    return 1;
}

static void directory_matches(struct matches *matches, const char *directory, size_t length,
                              const char *prefix, int command, int path_search)
{
    char path[COMPLETE_PATH];
    if (length >= sizeof path - COMPLETE_NAME - 1)
        return;
    if (length == 0) {
        directory = ".";
        length = 1;
    }
    memcpy(path, directory, length);
    path[length] = '\0';
    DIR *dir = opendir(path);
    if (dir == NULL)
        return;
    if (path[length - 1] != '/')
        path[length++] = '/';

    struct matches found = *matches;
    size_t prefix_length = strlen(prefix);
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (entry == NULL)
            break;
        if (!usable_name(entry->d_name, prefix, prefix_length))
            continue;
        strcpy(path + length, entry->d_name);
        struct stat info;
        int stat_ok = stat(path, &info) == 0;
        int is_dir = stat_ok && S_ISDIR(info.st_mode);
        if (command && (!is_dir || path_search) &&
            (!stat_ok || !S_ISREG(info.st_mode) || access(path, X_OK) < 0))
            continue;
        match(&found, entry->d_name, is_dir);
    }
    int read_error = errno;
    if (closedir(dir) == 0 && read_error == 0)
        *matches = found;
}

/* Find a literal word at the cursor. The real word scanner walks preceding
 * quotes and substitutions without expanding or executing them. */
static const char *completion_word(const char *text, int *command)
{
    const char *cursor = text;
    int redirect = 0;
    *command = 1;
    while (*cursor != '\0') {
        char c = *cursor;
        if (c == '#')
            return NULL;
        if (c == ' ' || c == '\t') {
            cursor++;
        } else if (strchr("\n;|&()", c) != NULL) {
            *command = 1;
            redirect = 0;
            cursor++;
        } else if (c == '<' || c == '>') {
            cursor++;
            redirect = 1;
            if (*cursor == c || *cursor == '&' || (c == '>' && *cursor == '|')) {
                if (c == '<' && *cursor == '<')
                    return NULL;      /* here-document delimiter or body */
                cursor++;
            }
        } else {
            struct sh_word word;
            struct sh_syntax_error error;
            if (sh_scan_word(&cursor, &word, &error) < 0)
                return NULL;
            if (*cursor == '\0') {
                if (redirect)
                    *command = 0;
                if (*command && word.name_length != 0)
                    return NULL;
                return word.text;
            }
            if ((*cursor == '<' || *cursor == '>') &&
                sh_fd_number(word.text, word.length) >= 0)
                continue;
            if (redirect)
                redirect = 0;
            else if (word.name_length == 0)
                *command = 0;
        }
    }
    if (redirect)
        *command = 0;
    return cursor;
}

static int literal_prefix(const char *word, char path[COMPLETE_PATH])
{
    size_t length = 0;
    while (*word != '\0') {
        if (length == COMPLETE_PATH - 1)
            return -1;
        if (*word == '\\') {
            word++;
            if (*word == '\n') {
                word++;
                continue;
            }
        } else if (strchr("'\"$`~*?[", *word) != NULL) {
            return -1;
        }
        if (!literal_byte((unsigned char)*word))
            return -1;
        path[length++] = *word++;
    }
    path[length] = '\0';
    return 0;
}

static void path_matches(const struct sh_state *shell, struct matches *matches, const char *prefix)
{
    const char *path = sh_getvar(shell, "PATH");
    if (path == NULL)
        path = SH_DEFAULT_PATH;
    for (;;) {
        const char *end = strchr(path, ':');
        directory_matches(matches, path, end == NULL ? strlen(path) : (size_t)(end - path),
                          prefix, 1, 1);
        if (end == NULL)
            break;
        path = end + 1;
    }
}

size_t sh_complete(const struct sh_state *shell, const char *text, char *out,
                   size_t capacity, int add_space)
{
    int command;
    const char *word = completion_word(text, &command);
    char path[COMPLETE_PATH];
    if (word == NULL || literal_prefix(word, path) < 0)
        return 0;
    struct matches matches = {0};
    char *slash = strrchr(path, '/');
    const char *prefix = slash == NULL ? path : slash + 1;
    if (command && slash == NULL)
        path_matches(shell, &matches, prefix);
    else
        directory_matches(&matches, path, (size_t)(prefix - path), prefix, command, 0);
    if (!matches.found)
        return 0;

    size_t written = 0;
    for (size_t i = strlen(prefix); i < matches.common; i++) {
        char c = matches.name[i];
        /* Escape shell syntax, including '#' or '=' at the start of a word. */
        int escape = strchr(" \t;|&<>()'\"$`~*?[]\\#={}!", c) != NULL;
        if ((size_t)(1 + escape) > capacity - written)
            return 0;
        if (escape)
            out[written++] = '\\';
        out[written++] = c;
    }
    if (!matches.multiple && (matches.directory || add_space)) {
        if (written == capacity)
            return 0;
        out[written++] = matches.directory ? '/' : ' ';
    }
    return written;
}
