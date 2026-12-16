#include "gameplay/tweak.h"

#include <stddef.h>

static NwTweak *nw_tweak_list;

void nw_tweak(NwTweak *t, float *field, const char *name, float retail, float value)
{
    if (!t->field) {
        t->name = name;
        t->field = field;
        t->written = retail;
        t->next = nw_tweak_list;
        nw_tweak_list = t;
    }
    if (*field == t->written) {
        *field = value;
    }
    t->retail = retail;
    t->written = value;
}

const NwTweak *nw_tweaks(void)
{
    return nw_tweak_list;
}
