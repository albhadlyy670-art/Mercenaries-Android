#ifndef NUWORLD_GAMEPLAY_ROOMLOOK_H
#define NUWORLD_GAMEPLAY_ROOMLOOK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx/rndr.h"
#include "gfx/vif.h"

struct nugscn_s;
struct numtl_s;

typedef enum NwRoomGroup {
    NW_ROOM_FLOOR,
    NW_ROOM_STONE,
    NW_ROOM_MACHINE,
    NW_ROOM_WORLDS,
    NW_ROOM_PICTURES,
    NW_ROOM_SCREENS,
    NW_ROOM_GROUPS
} NwRoomGroup;

enum { NW_ROOM_EARTH, NW_ROOM_WATER, NW_ROOM_FIRE, NW_ROOM_AIR, NW_ROOM_SPACE, NW_ROOM_WORLD_COUNT };

typedef struct NwRoomLook {
    int dark_gain;    /* % */
    int dark_floor;   /* 0-255 */
    int dark_tint[3]; /* % */
    int dark_keep;    /* % */
    bool grey_vertices;
    bool keep[NW_ROOM_GROUPS];
    uint8_t worlds[NW_ROOM_WORLD_COUNT][3];
    int glow_gain; /* % */
    uint8_t hub[3];
    int room_light; /* %, 0 = off */
    bool logo;
    bool relics_only;
    bool pedestals;
    int mark_rock; /* % rock colour in the mark */
    bool preview_relics;
} NwRoomLook;

extern const char *const nw_room_group_names[NW_ROOM_GROUPS];
extern const char *const nw_room_world_names[NW_ROOM_WORLD_COUNT];

void nw_room_look_default(NwRoomLook *look);
bool nw_room_look_parse(NwRoomLook *look, const char *text, size_t size);
/* SDL_free */
char *nw_room_look_text(const NwRoomLook *look, size_t *size);

/* any thread */
void nw_room_look_get(NwRoomLook *look);
void nw_room_look_set(const NwRoomLook *look);
bool nw_room_look_start(const char *file);

/* game thread, port/nugscn.c */
void nw_room_look_begin(const char *file);
bool nw_room_look_loading(void);
NwTexRecolour nw_room_look_texture(int index);
void nw_room_look_material(int index, int tex, struct numtl_s *mtl);
bool nw_room_look_mesh(int obj, int mtl, NwVifMesh *mesh);
void nw_room_look_place(const struct nugscn_s *scene, int obj, int mtl, NwVifMesh *mesh);
void nw_room_look_end(void);

/* game thread */
bool nw_room_look_preview_relics(void);
int nw_room_look_mark_rock(void);
struct numtl_s *nw_room_look_marbled(void);
int nw_room_look_world(float x, float z);
void nw_room_look_world_rgb(int world, uint8_t rgb[3]);

#endif
