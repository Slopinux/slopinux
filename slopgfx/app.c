#include <string.h>

#include "app.h"

static const struct application catalogue[] = {
    {"counter", "Counter", counter_frame},
    {"palette", "Palette", palette_frame},
};

const struct session default_session = {{&catalogue[0], &catalogue[0]}};

const struct application *app_find(const char *name)
{
    for (unsigned i = 0; i < sizeof catalogue / sizeof catalogue[0]; i++)
        if (!strcmp(name, catalogue[i].name))
            return &catalogue[i];
    return NULL;
}

int session_parse(struct session *session, int count, char **names)
{
    if (count < 0 || count > 2)
        return -1;
    struct session result = {{NULL, NULL}};
    for (int i = 0; i < count && i < 2; i++) {
        result.apps[i] = app_find(names[i]);
        if (!result.apps[i])
            return -1;
    }
    *session = count ? result : default_session;
    return 0;
}
