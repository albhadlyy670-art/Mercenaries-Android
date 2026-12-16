#ifndef NUWORLD_GAMEPLAY_TWEAK_H
#define NUWORLD_GAMEPLAY_TWEAK_H

typedef struct NwTweak {
    const char *name;
    float *field;
    float retail;
    float written;
    struct NwTweak *next;
} NwTweak;

#define NW_TWEAK(tweak, field, retail, value) nw_tweak(&(tweak), &(field), #field, (retail), (value))
void nw_tweak(NwTweak *t, float *field, const char *name, float retail, float value);
/* Every tweak applied so far. */
const NwTweak *nw_tweaks(void);

#endif
