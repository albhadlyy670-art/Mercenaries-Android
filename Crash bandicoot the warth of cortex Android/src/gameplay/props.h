#ifndef NUWORLD_GAMEPLAY_PROPS_H
#define NUWORLD_GAMEPLAY_PROPS_H

#include <stddef.h>
#include <stdint.h>

#include "gameplay/nwscene.h"

#define NW_PROPS_BLINK 8

typedef struct NwProps {
    const uint8_t *scene;
    size_t size;
    int nblink;
    char blink[NW_PROPS_BLINK][NW_SCENE_MATERIAL_NAME + 1]; /* material names, phase = index */
    int blink_ms;
    int lit;      /* phases lit at a time */
    int dim;      /* % */
} NwProps;

/* game thread */
void nw_props_draw(const NwProps *p);
void nw_props_release(void);

#endif
