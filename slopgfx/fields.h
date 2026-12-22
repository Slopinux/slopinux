#ifndef SLOPGFX_FIELDS_H
#define SLOPGFX_FIELDS_H

#include "app.h"

struct fields {
    struct field_text text;
    uint16_t clip[TEXT_LIMIT+1];
    unsigned active, cursor[2], anchor[2], start[2];
};

int field_decode(uint16_t *out, const char *input);
int field_valid(const uint16_t *line);
unsigned fields_selection(const struct fields *f);
int fields_copy(const struct field_text *text, unsigned selection, uint16_t *out);
/* Returns -1 if a replacement would exceed TEXT_LIMIT. */
int fields_event(struct fields *f, struct message m);
void fields_set(struct fields *f, unsigned row, const uint16_t *text);
void fields_draw(struct fields *f, struct gfx_surface *s);
struct fields *fields_client(void);
int fields_frame(struct gfx_surface *s, struct message m, unsigned *state);

#endif
