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

/* The words of the simple command before the cursor word, for the completion
 * hook (D-137). `plain` is cleared by an assignment prefix, a redirection or
 * too many words; `earlier` is set when the line has a command before this one
 * (`;`, `&`, `|`, `&&`, `||`, `)` or a newline came first), whose effect on
 * PATH, functions or the directory Tab cannot know. The hook then does not run. */
struct command_words {
    const char *text[SH_HOOK_WORDS + 1];
    size_t length[SH_HOOK_WORDS + 1];
    size_t count;
    int plain;
    int earlier;
};

static void record(struct command_words *words, const struct sh_word *word)
{
    if (words->count == SH_HOOK_WORDS + 1) {
        words->plain = 0;
        return;
    }
    words->text[words->count] = word->text;
    words->length[words->count++] = word->length;
}

/* Find a literal word at the cursor. The real word scanner walks preceding
 * quotes and substitutions without expanding or executing them. */
static const char *completion_word(const char *text, int *command, struct command_words *words)
{
    const char *cursor = text;
    int redirect = 0;
    *command = 1;
    words->count = 0;
    words->plain = 1;
    words->earlier = 0;
    while (*cursor != '\0') {
        char c = *cursor;
        if (c == '#')
            return NULL;
        if (c == ' ' || c == '\t') {
            cursor++;
        } else if (strchr("\n;|&()", c) != NULL) {
            *command = 1;
            redirect = 0;
            words->count = 0;
            words->plain = 1;
            if (c != '(')
                words->earlier = 1;
            cursor++;
        } else if (c == '<' || c == '>') {
            cursor++;
            redirect = 1;
            words->plain = 0;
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
            if (redirect) {
                redirect = 0;
            } else if (word.name_length == 0 || !*command) {
                *command = 0;
                record(words, &word);
            } else {
                words->plain = 0;              /* an assignment prefix */
            }
        }
    }
    if (redirect)
        *command = 0;
    return cursor;
}

/* The literal text of `word` (`size` bytes) without its backslashes, as a
 * string in `out`; -1 for quotes, expansions, patterns or control bytes. */
static long literal_text(const char *word, size_t size, char *out, size_t capacity)
{
    const char *end = word + size;
    size_t length = 0;
    while (word < end) {
        if (length + 1 >= capacity)
            return -1;
        if (*word == '\\') {
            if (++word == end)
                return -1;
            if (*word == '\n') {
                word++;
                continue;
            }
        } else if (strchr("'\"$`~*?[", *word) != NULL) {
            return -1;
        }
        if (!literal_byte((unsigned char)*word))
            return -1;
        out[length++] = *word++;
    }
    out[length] = '\0';
    return (long)length;
}

static int literal_prefix(const char *word, char path[COMPLETE_PATH])
{
    return literal_text(word, strlen(word), path, COMPLETE_PATH) < 0 ? -1 : 0;
}

static void hook_found(void *context, const char *name)
{
    match(context, name, 0);
}

/* Candidates from the command's completion helper (complete-hook.c) for the
 * literal word `typed`; 0 when the hook does not apply or offers nothing. */
static int hook_matches(struct sh_state *shell, const struct command_words *words,
                        char *typed, struct matches *matches)
{
    static char text[SH_INPUT_MAX + SH_HOOK_WORDS + 1];
    char *argv[SH_HOOK_WORDS + 2];
    if (!words->plain || words->earlier || words->count == 0 ||
        !sh_complete_hook_wanted(shell, words->text[0], words->length[0]))
        return 0;
    size_t used = 0, count = 0;
    for (size_t i = 1; i < words->count; i++) {
        long length = literal_text(words->text[i], words->length[i], text + used,
                                   sizeof text - used);
        if (length < 0)
            return 0;
        argv[count++] = text + used;
        used += (size_t)length + 1;
    }
    argv[count++] = typed;
    argv[count] = NULL;
    return sh_complete_hook(shell, argv, hook_found, matches) > 0 && matches->found;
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

size_t sh_complete(struct sh_state *shell, const char *text, char *out,
                   size_t capacity, int add_space)
{
    int command;
    struct command_words words;
    const char *word = completion_word(text, &command, &words);
    char path[COMPLETE_PATH];
    if (word == NULL || literal_prefix(word, path) < 0)
        return 0;
    struct matches matches = {0};
    char *slash = strrchr(path, '/');
    const char *prefix = slash == NULL ? path : slash + 1;
    if (!command && hook_matches(shell, &words, path, &matches))
        prefix = path;                 /* the helper completes the whole word */
    else if (command && slash == NULL)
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
