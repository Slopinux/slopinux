#ifndef SLOPBOX_COMMON_H
#define SLOPBOX_COMMON_H

#include <stddef.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>

extern const char *box_progname;

void box_error(const char *format, ...) __attribute__((format(printf, 1, 2)));
void box_perror(const char *path);
void box_write_error(void);
int box_usage(const char *usage);

int box_parse_uint(const char *text, unsigned int *value);
int box_parse_octal(const char *text, unsigned int *value);
int box_parse_number(const char *text, long long *value);
int box_parse_owner(const char *text, uid_t *uid, gid_t *gid);

FILE *box_open_input(const char *path, int *close_it);
char *box_path_join(const char *directory, const char *name);
const char *box_basename(const char *path);
int box_is_dot(const char *name);
int box_glob_match(const char *pattern, const char *text);

void box_mode_string(mode_t mode, char result[11]);
int box_read_all(FILE *stream, char **data, size_t *length);
int box_safe_removal(const char *path);
int box_remove_tree(const char *path, int force);
int box_copy_file(const char *source, const char *destination, int preserve);

#endif
