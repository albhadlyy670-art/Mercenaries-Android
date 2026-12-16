#ifndef NUWORLD_GAMEPLAY_SNOWFALL_H
#define NUWORLD_GAMEPLAY_SNOWFALL_H

#define NW_SNOWFALL_LAYERS 10
#define NW_SNOWFALL_FLAKES 4096

typedef struct NwSnowfall {
    int layers, flakes;
    float range, size, density, fall, sway; /* fall, sway: share of range per 50 Hz frame */
    float colour[3];
} NwSnowfall;

/* game thread, debris pass */
void nw_snowfall_draw(const NwSnowfall *s);
void nw_snowfall_release(void);

#endif
