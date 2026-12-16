#include "gameplay/roomlook.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gameplay/holiday.h"
#include "nu3d/nugscn.h"
#include "nu3d/numtl.h"
#include "nu_port.h"
#include "platform/log.h"
#include "save/savedoc.h"

extern s32 Level;
extern const unsigned char nw_room_look_toml[];
extern const size_t nw_room_look_toml_size;

#define NW_ROOM_LEVEL 0x25
#define NW_ROOM_SCENE "levels\\b\\hub\\hub.gsc"
#define NW_ROOM_MATERIALS 512

const char *const nw_room_group_names[NW_ROOM_GROUPS] = { "floor",  "stone",    "machine",
                                                          "worlds", "pictures", "screens" };
const char *const nw_room_world_names[NW_ROOM_WORLD_COUNT] = { "earth", "water", "fire", "air", "space" };

/* degrees, atan2(z, x) */
static const float nw_room_world_yaw[NW_ROOM_WORLD_COUNT] = { 30.0f, -30.0f, -90.0f, -150.0f, 150.0f };
#define NW_ROOM_LIGHT_NEAR 1.0f
#define NW_ROOM_LIGHT_FAR 5.5f
#define NW_ROOM_LIGHT_FULL 30.0f
#define NW_ROOM_LIGHT_NONE 40.0f
#define NW_ROOM_LIGHT_LIFT 1.5f

enum { NW_ROOM_KEEP, NW_ROOM_DARK, NW_ROOM_GLOW };
enum { NW_ROOM_BACKDROP = NW_ROOM_GROUPS, NW_ROOM_SIGN };

static const NwRoomLook nw_room_look_base = { .dark_gain = 100, .dark_tint = { 100, 100, 100 }, .glow_gain = 100 };

static struct {
    SDL_SpinLock lock;
    NwRoomLook next; /* under lock */
    NwRoomLook now;  /* game thread */
    bool loading;
    uint8_t kind[NW_ROOM_MATERIALS];
    struct numtl_s *marbled;
} nw_room_look;

void nw_room_look_default(NwRoomLook *look)
{
    *look = nw_room_look_base;
    nw_room_look_parse(look, (const char *)nw_room_look_toml, nw_room_look_toml_size);
}

static const NwDocValue *nw_room_value(const NwDocTable *t, const char *name, NwDocType type, bool *ok)
{
    const NwDocValue *v = nw_doc_get(t, name);
    if (v && v->type != type) {
        *ok = SDL_SetError("%s: wrong type", name);
        return NULL;
    }
    return v;
}

static void nw_room_int(const NwDocTable *t, const char *name, int lo, int hi, int *out, bool *ok)
{
    const NwDocValue *v = nw_room_value(t, name, NW_DOC_INT, ok);
    if (v && (v->i < lo || v->i > hi)) {
        *ok = SDL_SetError("%s: %d to %d", name, lo, hi);
    } else if (v) {
        *out = (int)v->i;
    }
}

static void nw_room_bool(const NwDocTable *t, const char *name, bool *out, bool *ok)
{
    const NwDocValue *v = nw_room_value(t, name, NW_DOC_BOOL, ok);
    if (v) {
        *out = v->i != 0;
    }
}

static const NwDocValue *nw_room_list(const NwDocTable *t, const char *name, size_t lo, size_t hi, NwDocType type,
                                      bool *ok)
{
    const NwDocValue *v = nw_room_value(t, name, NW_DOC_ARRAY, ok);
    for (size_t i = 0; v && i < v->len; i++) {
        if (v->items[i].type != type) {
            *ok = SDL_SetError("%s: wrong type", name);
            return NULL;
        }
    }
    if (v && (v->len < lo || v->len > hi)) {
        *ok = SDL_SetError("%s: %zu to %zu items", name, lo, hi);
        return NULL;
    }
    return v;
}

bool nw_room_look_parse(NwRoomLook *look, const char *text, size_t size)
{
    NwDoc doc;
    if (!nw_doc_init(&doc)) {
        return false;
    }
    bool ok = nw_doc_parse(&doc, text, size);
    const NwDocTable *t = ok ? doc.tables[0] : NULL;
    NwRoomLook l = *look;
    if (t) {
        nw_room_int(t, "dark_gain", 0, 200, &l.dark_gain, &ok);
        nw_room_int(t, "dark_floor", 0, 255, &l.dark_floor, &ok);
        nw_room_int(t, "dark_keep", 0, 100, &l.dark_keep, &ok);
        nw_room_int(t, "glow_gain", 0, 400, &l.glow_gain, &ok);
        nw_room_int(t, "room_light", 0, 100, &l.room_light, &ok);
        nw_room_int(t, "mark_rock", 0, 100, &l.mark_rock, &ok);
        nw_room_bool(t, "grey_vertices", &l.grey_vertices, &ok);
        nw_room_bool(t, "logo", &l.logo, &ok);
        nw_room_bool(t, "relics_only", &l.relics_only, &ok);
        nw_room_bool(t, "pedestals", &l.pedestals, &ok);
        nw_room_bool(t, "preview_relics", &l.preview_relics, &ok);
        const NwDocValue *v = nw_room_list(t, "dark_tint", 3, 3, NW_DOC_INT, &ok);
        for (int k = 0; v && k < 3; k++) {
            l.dark_tint[k] = (int)SDL_clamp(v->items[k].i, 0, 300);
        }
        v = nw_room_list(t, "worlds", NW_ROOM_WORLD_COUNT, NW_ROOM_WORLD_COUNT, NW_DOC_INT, &ok);
        for (int w = 0; v && w < NW_ROOM_WORLD_COUNT; w++) {
            uint32_t rgb = (uint32_t)v->items[w].i;
            l.worlds[w][0] = (uint8_t)(rgb >> 16);
            l.worlds[w][1] = (uint8_t)(rgb >> 8);
            l.worlds[w][2] = (uint8_t)rgb;
        }
        v = nw_room_value(t, "hub", NW_DOC_INT, &ok);
        if (v) {
            l.hub[0] = (uint8_t)(v->i >> 16);
            l.hub[1] = (uint8_t)(v->i >> 8);
            l.hub[2] = (uint8_t)v->i;
        }
        v = nw_room_list(t, "keep", 0, NW_ROOM_GROUPS, NW_DOC_STR, &ok);
        if (v) {
            SDL_zeroa(l.keep);
        }
        for (size_t i = 0; v && i < v->len; i++) {
            int g = 0;
            while (g < NW_ROOM_GROUPS && (SDL_strlen(nw_room_group_names[g]) != v->items[i].len ||
                                          SDL_memcmp(nw_room_group_names[g], v->items[i].bytes, v->items[i].len))) {
                g++;
            }
            if (g == NW_ROOM_GROUPS) {
                ok = SDL_SetError("keep: no group \"%.*s\"", (int)v->items[i].len, (const char *)v->items[i].bytes);
                break;
            }
            l.keep[g] = true;
        }
    }
    nw_doc_free(&doc);
    if (ok) {
        *look = l;
    }
    return ok;
}

static bool nw_room_put(NwDoc *doc, const char *name, NwDocValue v)
{
    return nw_doc_set(doc, doc->tables[0], name, &v);
}

static bool nw_room_put_ints(NwDoc *doc, const char *name, const int *items, size_t n, int hex)
{
    NwDocValue v;
    if (!nw_doc_array(&v, n)) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        v.items[i] = nw_doc_int(items[i], hex);
    }
    return nw_doc_set(doc, doc->tables[0], name, &v);
}

char *nw_room_look_text(const NwRoomLook *look, size_t *size)
{
    NwDoc doc;
    if (!nw_doc_init(&doc)) {
        return NULL;
    }
    int worlds[NW_ROOM_WORLD_COUNT], nkeep = 0;
    for (int w = 0; w < NW_ROOM_WORLD_COUNT; w++) {
        worlds[w] = look->worlds[w][0] << 16 | look->worlds[w][1] << 8 | look->worlds[w][2];
    }
    for (int g = 0; g < NW_ROOM_GROUPS; g++) {
        nkeep += look->keep[g];
    }
    NwDocValue keep;
    bool ok = nw_doc_array(&keep, (size_t)nkeep);
    for (int g = 0, i = 0; ok && g < NW_ROOM_GROUPS; g++) {
        if (look->keep[g]) {
            ok = nw_doc_str(&keep.items[i++], nw_room_group_names[g], SDL_strlen(nw_room_group_names[g]));
        }
    }
    ok = ok && nw_doc_set(&doc, doc.tables[0], "keep", &keep) &&
         nw_room_put(&doc, "dark_gain", nw_doc_int(look->dark_gain, 0)) &&
         nw_room_put(&doc, "dark_floor", nw_doc_int(look->dark_floor, 0)) &&
         nw_room_put_ints(&doc, "dark_tint", look->dark_tint, 3, 0) &&
         (!look->dark_keep || nw_room_put(&doc, "dark_keep", nw_doc_int(look->dark_keep, 0))) &&
         nw_room_put(&doc, "grey_vertices", nw_doc_bool(look->grey_vertices)) &&
         nw_room_put_ints(&doc, "worlds", worlds, NW_ROOM_WORLD_COUNT, 6) &&
         nw_room_put(&doc, "glow_gain", nw_doc_int(look->glow_gain, 0)) &&
         nw_room_put(&doc, "hub", nw_doc_int(look->hub[0] << 16 | look->hub[1] << 8 | look->hub[2], 6)) &&
         nw_room_put(&doc, "room_light", nw_doc_int(look->room_light, 0)) &&
         nw_room_put(&doc, "logo", nw_doc_bool(look->logo)) &&
         nw_room_put(&doc, "relics_only", nw_doc_bool(look->relics_only)) &&
         nw_room_put(&doc, "pedestals", nw_doc_bool(look->pedestals)) &&
         nw_room_put(&doc, "mark_rock", nw_doc_int(look->mark_rock, 0)) &&
         (!look->preview_relics || nw_room_put(&doc, "preview_relics", nw_doc_bool(true)));
    char *text = ok ? nw_doc_write(&doc,
                                   "The NuWorld Warp Room's look (gameplay/roomlook.h).\n"
                                   "keep: groups left as the disc has them: floor, stone, machine, worlds, pictures, "
                                   "screens\n"
                                   "dark_gain, dark_floor, dark_tint: every other group, by brightness\n"
                                   "dark_keep: percent of the disc's colour kept under it\n"
                                   "worlds: the backdrop behind warp rooms 1 to 5 (earth, water, fire, air, space)\n"
                                   "hub: the hub's own colour (the NuWorld mark's background): the load/save "
                                   "screen's wall\n"
                                   "room_light: percent of colour in the light on what is darkened (0 none): each "
                                   "warp room's colour there, the hub's around its centre and at the screen\n"
                                   "mark_rock: percent of a room's rock colour in the NuWorld mark on its pedestals "
                                   "(0 the mark's own, 100 bare rock)",
                                   size)
                    : NULL;
    nw_doc_free(&doc);
    return text;
}

void nw_room_look_get(NwRoomLook *look)
{
    SDL_LockSpinlock(&nw_room_look.lock);
    *look = nw_room_look.next;
    SDL_UnlockSpinlock(&nw_room_look.lock);
}

void nw_room_look_set(const NwRoomLook *look)
{
    SDL_LockSpinlock(&nw_room_look.lock);
    nw_room_look.next = *look;
    SDL_UnlockSpinlock(&nw_room_look.lock);
}

bool nw_room_look_start(const char *file)
{
    NwRoomLook look;
    nw_room_look_default(&look);
    size_t size = 0;
    char *text = file ? SDL_LoadFile(file, &size) : NULL;
    bool ok = !file || (text && nw_room_look_parse(&look, text, size));
    SDL_free(text);
    if (ok) {
        nw_room_look_set(&look);
    }
    return ok;
}

#define NW_ROOM_MARBLED 29

static int nw_room_group(int index)
{
    if (index < 0) {
        return NW_ROOM_MACHINE;
    }
    if (index <= 2) {
        return NW_ROOM_BACKDROP;
    }
    if (index == 3 || index == 34) {
        return NW_ROOM_FLOOR;
    }
    if (index == 35) {
        return NW_ROOM_STONE;
    }
    if ((index >= 28 && index <= 33) || (index >= 36 && index <= 39) || index == 61 || index == 69 || index == 70 ||
        index == 85) {
        return NW_ROOM_WORLDS;
    }
    if ((index >= 4 && index <= 27) || index == 60 || (index >= 62 && index <= 68) || index == 84) {
        return NW_ROOM_PICTURES;
    }
    if (index >= 71 && index <= 77) {
        return NW_ROOM_SCREENS;
    }
    if (index >= 78 && index <= 83) {
        return NW_ROOM_SIGN;
    }
    return NW_ROOM_MACHINE;
}

static int nw_room_kind(int index)
{
    const NwRoomLook *l = &nw_room_look.now;
    int g = nw_room_group(index);
    if (g == NW_ROOM_BACKDROP) {
        return NW_ROOM_GLOW;
    }
    if (g == NW_ROOM_SIGN) {
        return NW_ROOM_KEEP;
    }
    return l->keep[g] ? NW_ROOM_KEEP : NW_ROOM_DARK;
}

static bool nw_room_backdrop(int obj, int mtl)
{
    return (mtl == 0 && obj >= 0 && obj <= 8) || (mtl == 4 && obj >= 10 && obj <= 18);
}

static int nw_room_luma(const uint8_t *c)
{
    return (77 * c[0] + 150 * c[1] + 29 * c[2]) >> 8;
}

static void nw_room_dark(uint8_t *c)
{
    const NwRoomLook *l = &nw_room_look.now;
    int v = l->dark_floor + nw_room_luma(c) * l->dark_gain / 100;
    for (int k = 0; k < 3; k++) {
        int dark = SDL_clamp(v * l->dark_tint[k] / 100, 0, 255);
        c[k] = (uint8_t)((c[k] * l->dark_keep + dark * (100 - l->dark_keep)) / 100);
    }
}

static void nw_room_grey(uint8_t *c)
{
    c[0] = c[1] = c[2] = SDL_max(c[0], SDL_max(c[1], c[2]));
}

static void nw_room_each(NwTex *t, void (*fn)(uint8_t *c))
{
    for (uint32_t i = 0; i < t->ncolours; i++) {
        fn(t->clut[i]);
    }
    for (uint32_t i = 0; !t->ncolours && i < t->nlevels; i++) {
        size_t n = (size_t)t->levels[i].width * t->levels[i].height;
        for (size_t k = 0; k < n; k++) {
            fn(t->levels[i].texels + k * 4);
        }
    }
}

static void nw_room_dark_texture(NwTex *t, const void *user)
{
    (void)user;
    nw_room_each(t, nw_room_dark);
}

static void nw_room_glow_texture(NwTex *t, const void *user)
{
    (void)user;
    nw_room_each(t, nw_room_grey);
}

void nw_room_look_begin(const char *file)
{
    nw_room_look.loading =
        Level == NW_ROOM_LEVEL && file && SDL_strcasecmp(file, NW_ROOM_SCENE) == 0 && nw_holiday_look();
    if (nw_room_look.loading) {
        nw_room_look.marbled = NULL;
        nw_room_look_get(&nw_room_look.now);
        SDL_memset(nw_room_look.kind, NW_ROOM_DARK, sizeof(nw_room_look.kind));
    }
}

bool nw_room_look_loading(void)
{
    return nw_room_look.loading;
}

void nw_room_look_end(void)
{
    nw_room_look.loading = false;
}

NwTexRecolour nw_room_look_texture(int index)
{
    switch (nw_room_kind(index)) {
    case NW_ROOM_DARK:
        return nw_room_dark_texture;
    case NW_ROOM_GLOW:
        return nw_room_glow_texture;
    }
    return NULL;
}

void nw_room_look_material(int index, int tex, struct numtl_s *mtl)
{
    int kind = nw_room_kind(tex);
    if (index >= 0 && index < NW_ROOM_MATERIALS) {
        nw_room_look.kind[index] = (uint8_t)kind;
    }
    if (tex == NW_ROOM_MARBLED && !nw_room_look.marbled) {
        nw_room_look.marbled = mtl;
    }
    if (tex >= 0 || kind != NW_ROOM_DARK) {
        return;
    }
    uint8_t c[3] = { (uint8_t)SDL_clamp(mtl->diffuse.r * 510.0f, 0.0f, 255.0f),
                     (uint8_t)SDL_clamp(mtl->diffuse.g * 510.0f, 0.0f, 255.0f),
                     (uint8_t)SDL_clamp(mtl->diffuse.b * 510.0f, 0.0f, 255.0f) };
    nw_room_dark(c);
    mtl->diffuse.r = c[0] / 510.0f;
    mtl->diffuse.g = c[1] / 510.0f;
    mtl->diffuse.b = c[2] / 510.0f;
}

bool nw_room_look_mesh(int obj, int mtl, NwVifMesh *mesh)
{
    if (nw_room_backdrop(obj, mtl)) {
        return true;
    }
    int kind = mtl >= 0 && mtl < NW_ROOM_MATERIALS ? nw_room_look.kind[mtl] : NW_ROOM_DARK;
    for (uint32_t i = 0; i < mesh->nverts && kind == NW_ROOM_DARK && nw_room_look.now.grey_vertices; i++) {
        uint8_t *c = mesh->verts[i].col;
        c[0] = c[1] = c[2] = (uint8_t)nw_room_luma(c);
    }
    return kind == NW_ROOM_DARK && nw_room_look.now.room_light > 0;
}

static void nw_room_world_colour(float yaw, float out[3])
{
    const NwRoomLook *l = &nw_room_look.now;
    int best = 0, next = 0;
    float best_d = 360.0f, span = 360.0f;
    for (int i = 0; i < NW_ROOM_WORLD_COUNT; i++) {
        float d = fmodf(yaw - nw_room_world_yaw[i] + 720.0f, 360.0f);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    for (int i = 0; i < NW_ROOM_WORLD_COUNT; i++) {
        float d = fmodf(nw_room_world_yaw[i] - nw_room_world_yaw[best] + 720.0f, 360.0f);
        if (d > 0.0f && d < span) {
            span = d;
            next = i;
        }
    }
    float t = best_d / span;
    t = t * t * (3.0f - 2.0f * t);
    for (int k = 0; k < 3; k++) {
        float a = l->worlds[best][k], b = l->worlds[next][k];
        out[k] = a + (b - a) * t;
    }
}

/* black: white light */
static void nw_room_hue(const float rgb[3], float out[3])
{
    float top = SDL_max(rgb[0], SDL_max(rgb[1], rgb[2]));
    float luma = (77.0f * rgb[0] + 150.0f * rgb[1] + 29.0f * rgb[2]) / 256.0f;
    float lift = luma > 0.0f ? SDL_min(top / luma, NW_ROOM_LIGHT_LIFT) / top : 0.0f;
    for (int k = 0; k < 3; k++) {
        out[k] = luma > 0.0f ? rgb[k] * lift : 1.0f;
    }
}

static void nw_room_light(float x, float z, uint8_t *c)
{
    const NwRoomLook *l = &nw_room_look.now;
    float yaw = atan2f(z, x) * (180.0f / 3.14159265f), rgb[3] = { 0.0f, 0.0f, 0.0f }, lights = 0.0f;
    for (int i = 0; i < NW_ROOM_WORLD_COUNT; i++) {
        float off = fabsf(fmodf(yaw - nw_room_world_yaw[i] + 540.0f, 360.0f) - 180.0f);
        float light = SDL_clamp((NW_ROOM_LIGHT_NONE - off) / (NW_ROOM_LIGHT_NONE - NW_ROOM_LIGHT_FULL), 0.0f, 1.0f);
        for (int k = 0; k < 3; k++) {
            rgb[k] += (float)l->worlds[i][k] * light;
        }
        lights += light;
    }
    float out = (sqrtf(x * x + z * z) - NW_ROOM_LIGHT_NEAR) / (NW_ROOM_LIGHT_FAR - NW_ROOM_LIGHT_NEAR);
    float share = SDL_clamp(out, 0.0f, 1.0f) * SDL_min(lights, 1.0f), colour = (float)l->room_light / 100.0f;
    float own[3] = { (float)l->hub[0], (float)l->hub[1], (float)l->hub[2] }, room[3], hub[3];
    nw_room_hue(rgb, room);
    nw_room_hue(own, hub);
    for (int k = 0; k < 3; k++) {
        float light = hub[k] + (room[k] - hub[k]) * share;
        c[k] = (uint8_t)SDL_min(255.0f, (float)c[k] * (1.0f - colour + colour * light));
    }
}

void nw_room_look_place(const struct nugscn_s *scene, int obj, int mtl, NwVifMesh *mesh)
{
    bool backdrop = nw_room_backdrop(obj, mtl);
    const struct numtx_s *m = NULL;
    for (int i = 0; i < scene->numinstance && !m; i++) {
        m = scene->instances[i].objid == obj ? &scene->instances[i].mtx : NULL;
    }
    float gain = (float)nw_room_look.now.glow_gain / 100.0f * (128.0f / 255.0f);
    for (uint32_t i = 0; m && i < mesh->nverts; i++) {
        const float *p = mesh->verts[i].pos;
        float x = p[0] * m->_00 + p[1] * m->_10 + p[2] * m->_20 + m->_30;
        float z = p[0] * m->_02 + p[1] * m->_12 + p[2] * m->_22 + m->_32;
        float rgb[3];
        uint8_t *c = mesh->verts[i].col;
        if (!backdrop) {
            nw_room_light(x, z, c);
            continue;
        }
        nw_room_world_colour(atan2f(z, x) * (180.0f / 3.14159265f), rgb);
        for (int k = 0; k < 3; k++) {
            c[k] = (uint8_t)SDL_min(255.0f, rgb[k] * gain);
        }
    }
}

bool nw_room_look_preview_relics(void)
{
    return nw_room_look.now.preview_relics;
}

int nw_room_look_mark_rock(void)
{
    return nw_room_look.now.mark_rock;
}

struct numtl_s *nw_room_look_marbled(void)
{
    return nw_room_look.marbled;
}

int nw_room_look_world(float x, float z)
{
    float yaw = atan2f(z, x) * (180.0f / 3.14159265f);
    int best = 0;
    float best_d = 360.0f;
    for (int i = 0; i < NW_ROOM_WORLD_COUNT; i++) {
        float d = fabsf(fmodf(yaw - nw_room_world_yaw[i] + 540.0f, 360.0f) - 180.0f);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

void nw_room_look_world_rgb(int world, uint8_t rgb[3])
{
    SDL_memcpy(rgb, nw_room_look.now.worlds[SDL_clamp(world, 0, NW_ROOM_WORLD_COUNT - 1)], 3);
}
