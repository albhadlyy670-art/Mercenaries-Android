#include "gameplay/previews.h"

#include <stdint.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gameplay/gameplay.h"
#include "gfx/packet.h"
#include "gfx/rndr.h"
#include "gfx/tex.h"
#include "nu3d/nugobj.h"
#include "nu3d/nugscn.h"
#include "nu3d/numtl.h"
#include "nu3d/nutex.h"
#include "numath/nutrig.h"
#include "platform/log.h"
#include "platform/paths.h"

struct hdata_s {
    s8 level[6];
    s8 i_spl[2];
    u8 barrier;
    u8 i_gdeb;
    short sfx;
};

/* Declared by no header. */
extern s32 Level;
extern s32 Hub;
extern s32 HubLevel;
extern s32 HubLevel_available;
extern f32 FINISHRADIUSHUB;
extern s32 hubleveltext_level;
extern u16 panel_head_xrot;
extern u16 panel_head_yrot;
extern struct hdata_s HData[6];
extern struct spltab_s SplTab[0x49];
extern struct objtab_s ObjTab[];
extern struct ldata_s LData[44];
extern struct nutexslot_s *tinfo;
s32 Draw3DObject(s32 object, struct nuvec_s *pos, u16 xrot, u16 yrot, u16 zrot, float scalex, float scaley,
                 float scalez, struct nugscn_s *scn, struct nuspecial_s *obj, s32 rot);
f32 NuFsqrt(f32 x);

#define NW_PREVIEWS_HUB 0x25
#define NW_PREVIEWS_SCREEN 0x16
#define NW_PREVIEWS_VIEW 0x17
#define NW_PREVIEWS_LEVELS 44
#define NW_PREVIEWS_ROOMS 5
#define NW_PREVIEWS_BOSS 5
#define NW_PREVIEWS_WIDTH 2048
#define NW_PREVIEWS_BOSS_SCALE 0.85f
#define NW_PREVIEWS_BOSS_STEP 0.04f
#define NW_PREVIEWS_BOSS_LIFT 2.8f
#define NW_PREVIEWS_BOSS_LEAVE 1.5f

enum {
    NW_PREVIEW_LEVEL,
    NW_PREVIEW_ARENA,
    NW_PREVIEW_FIGHTER,
    NW_PREVIEW_KINDS,
};

static const char *const nw_previews_suffix[NW_PREVIEW_KINDS] = { "", "_arena", "_boss" };
static const int nw_previews_spot[NW_PREVIEW_KINDS] = { 0, 1 * 2 + 2, 3 * 2 + 2 };

enum {
    NW_PREVIEW_NONE,
    NW_PREVIEW_WAITING,
    NW_PREVIEW_LOADING,
    NW_PREVIEW_LOADED,
    NW_PREVIEW_READY,
    NW_PREVIEW_FAILED,
};

typedef struct NwPreview {
    SDL_AtomicInt state;
    char *path;
    int aspect[2];
    int tid;
    struct numtl_s *mtl;
    struct nugeom_s *geom;
    NwGpuTex *gpu;
} NwPreview;

static char *nw_previews_dir;
static NwPreview nw_previews[NW_PREVIEWS_LEVELS][NW_PREVIEW_KINDS];
static SDL_Thread *nw_previews_thread;
static NwPreview *nw_previews_loading;
static struct nugeom_s *nw_previews_geom_shown;
static struct numtl_s *nw_previews_retail;
static int nw_previews_boss_room = -1;
static float nw_previews_boss_scale;
static bool nw_previews_boss_on;

void nw_previews_init(const char *data_root)
{
    SDL_free(nw_previews_dir);
    nw_previews_dir = data_root ? nw_paths_dir(data_root, "previews", false) : NULL;
}

static struct nugeom_s *nw_previews_geom(int level)
{
    const struct objtab_s *o = &ObjTab[NW_PREVIEWS_VIEW + level];
    const struct nuspecial_s *s = o->obj.special;
    const struct nugscn_s *scene = o->obj.scene;
    if (!s || !scene || !s->instance || s->instance->objid < 0 || s->instance->objid >= scene->numgobj) {
        return NULL;
    }
    for (struct nugobj_s *gobj = scene->gobjs[s->instance->objid]; gobj; gobj = gobj->next_gobj) {
        for (struct nugeom_s *g = gobj->geom; g; g = g->next) {
            if (g->mtl && g->mtl->tid > 0 && g->dmastream && !g->tristream &&
                ((NwGpuMesh *)g->dmastream)->mesh.nverts >= 3) {
                return g;
            }
        }
    }
    return NULL;
}

static bool nw_previews_aspect(const struct nugeom_s *g, int aspect[2])
{
    const NwVifMesh *mesh = &((NwGpuMesh *)g->dmastream)->mesh;
    float lo[2] = { mesh->verts[0].pos[0], mesh->verts[0].pos[1] }, hi[2] = { lo[0], lo[1] };
    for (uint32_t i = 1; i < mesh->nverts; i++) {
        for (int a = 0; a < 2; a++) {
            lo[a] = SDL_min(lo[a], mesh->verts[i].pos[a]);
            hi[a] = SDL_max(hi[a], mesh->verts[i].pos[a]);
        }
    }
    aspect[0] = (int)((hi[0] - lo[0]) * 1000.0f);
    aspect[1] = (int)((hi[1] - lo[1]) * 1000.0f);
    return aspect[0] > 0 && aspect[1] > 0;
}

static struct numtl_s *nw_previews_material(const struct numtl_s *from, int tid)
{
    struct numtl_s *mtl = NuMtlCreate(1);
    mtl->attrib = from->attrib;
    mtl->ambient = from->ambient;
    mtl->diffuse = from->diffuse;
    mtl->power = from->power;
    mtl->alpha = from->alpha;
    mtl->sort_pri = from->sort_pri;
    mtl->K = from->K;
    mtl->L = from->L;
    mtl->context = from->context;
    mtl->fxid = from->fxid;
    mtl->tid = tid;
    NuMtlUpdate(mtl);
    return mtl;
}

static SDL_Surface *nw_previews_scale(SDL_Surface *s, const SDL_Rect *from, int w, int h)
{
    SDL_Surface *out = s ? SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32) : NULL;
    if (out && (!SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE) ||
                !SDL_BlitSurfaceScaled(s, from, out, NULL, SDL_SCALEMODE_LINEAR))) {
        SDL_DestroySurface(out);
        out = NULL;
    }
    SDL_DestroySurface(s);
    return out;
}

static NwGpuTex *nw_previews_decode(const char *path, const int aspect[2])
{
    SDL_Surface *png = SDL_LoadPNG(path);
    SDL_Surface *img = png ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(png);
    if (!img) {
        return NULL;
    }
    SDL_Rect cut = { 0, 0, img->w, img->h };
    if ((int64_t)img->w * aspect[1] > (int64_t)img->h * aspect[0]) {
        cut.w = (int)((int64_t)img->h * aspect[0] / aspect[1]);
    } else {
        cut.h = (int)((int64_t)img->w * aspect[1] / aspect[0]);
    }
    cut.x = (img->w - cut.w) / 2;
    cut.y = (img->h - cut.h) / 2;
    if (cut.w < 8 || cut.h < 8) {
        SDL_DestroySurface(img);
        SDL_SetError("smaller than 8x8 after the cut to %d:%d", aspect[0], aspect[1]);
        return NULL;
    }
    img = nw_previews_scale(img, &cut, cut.w, cut.h);
    while (img && img->w > NW_PREVIEWS_WIDTH * 2) {
        img = nw_previews_scale(img, NULL, img->w / 2, img->h / 2);
    }
    if (img && img->w > NW_PREVIEWS_WIDTH) {
        img = nw_previews_scale(img, NULL, NW_PREVIEWS_WIDTH, (int)((int64_t)img->h * NW_PREVIEWS_WIDTH / img->w));
    }
    NwGpuTex *gpu = img ? SDL_calloc(1, sizeof(*gpu)) : NULL;
    uint8_t *texels = gpu ? SDL_malloc((size_t)img->w * (size_t)img->h * 4) : NULL;
    if (!texels) {
        SDL_free(gpu);
        SDL_DestroySurface(img);
        return NULL;
    }
    for (int y = 0; y < img->h; y++) {
        const uint8_t *row = (const uint8_t *)img->pixels + (size_t)y * (size_t)img->pitch;
        uint8_t *out = texels + (size_t)y * (size_t)img->w * 4;
        for (int x = 0; x < img->w * 4; x += 4) {
            out[x] = row[x];
            out[x + 1] = row[x + 1];
            out[x + 2] = row[x + 2];
            out[x + 3] = (uint8_t)((row[x + 3] * 128 + 127) / 255);
        }
    }
    gpu->tex.type = 3;
    gpu->tex.tcc = true;
    gpu->tex.nlevels = 1;
    gpu->tex.levels[0] = (NwTexLevel){ (uint32_t)img->w, (uint32_t)img->h, texels };
    SDL_DestroySurface(img);
    return gpu;
}

static int SDLCALL nw_previews_load(void *user)
{
    NwPreview *p = user;
    p->gpu = nw_previews_decode(p->path, p->aspect);
    if (!p->gpu) {
        nw_log_warn(NW_LOG_LOAD, "previews: %s: %s", p->path, SDL_GetError());
    }
    SDL_SetAtomicInt(&p->state, p->gpu ? NW_PREVIEW_LOADED : NW_PREVIEW_FAILED);
    return 0;
}

static void nw_previews_poll(void)
{
    NwPreview *p = nw_previews_loading;
    int state = p ? SDL_GetAtomicInt(&p->state) : NW_PREVIEW_NONE;
    if (state != NW_PREVIEW_LOADED && state != NW_PREVIEW_FAILED) {
        return;
    }
    SDL_WaitThread(nw_previews_thread, NULL);
    nw_previews_thread = NULL;
    nw_previews_loading = NULL;
    if (state == NW_PREVIEW_LOADED) {
        nw_ps2tx_set(&tinfo[p->tid - 1].ps2tex, p->gpu);
        p->gpu = NULL;
        SDL_SetAtomicInt(&p->state, NW_PREVIEW_READY);
    }
}

static void nw_previews_want(NwPreview *p)
{
    if (nw_previews_thread || SDL_GetAtomicInt(&p->state) != NW_PREVIEW_WAITING) {
        return;
    }
    SDL_SetAtomicInt(&p->state, NW_PREVIEW_LOADING);
    nw_previews_thread = SDL_CreateThread(nw_previews_load, "previews", p);
    if (nw_previews_thread) {
        nw_previews_loading = p;
    } else {
        nw_log_warn(NW_LOG_LOAD, "previews: %s", SDL_GetError());
        SDL_SetAtomicInt(&p->state, NW_PREVIEW_FAILED);
    }
}

static bool nw_previews_ready(const NwPreview *p)
{
    return SDL_GetAtomicInt((SDL_AtomicInt *)&p->state) == NW_PREVIEW_READY;
}

static bool nw_previews_is_boss(int level)
{
    for (int room = 0; room < NW_PREVIEWS_ROOMS; room++) {
        if (HData[room].level[NW_PREVIEWS_BOSS] == level) {
            return true;
        }
    }
    return false;
}

void nw_previews_level(void)
{
    if (!nw_profile.level_previews || Level != NW_PREVIEWS_HUB || !nw_previews_dir) {
        return;
    }
    for (int level = 0; level < NW_PREVIEWS_LEVELS; level++) {
        struct nugeom_s *g = nw_previews_geom(level);
        const char *name = LData[level].path ? SDL_strrchr(LData[level].path, '\\') : NULL;
        int aspect[2];
        if (!g || !name || !nw_previews_aspect(g, aspect)) {
            continue;
        }
        for (int kind = 0; kind < NW_PREVIEW_KINDS; kind++) {
            NwPreview *p = &nw_previews[level][kind];
            char *path = NULL;
            if (p->tid || (kind != NW_PREVIEW_LEVEL && !nw_previews_is_boss(level)) ||
                SDL_asprintf(&path, "%s%s%s.png", nw_previews_dir, name + 1, nw_previews_suffix[kind]) < 0) {
                continue;
            }
            if (!SDL_GetPathInfo(path, NULL)) {
                SDL_free(path);
                continue;
            }
            NW_DEVIATION(level_previews);
            struct nutex_s spec = { 3, 128, 128, 1, NULL, NULL };
            int tid = NuTexCreate(&spec);
            if (!tid) {
                SDL_free(path);
                continue;
            }
            struct nups2tex_s *t = &tinfo[tid - 1].ps2tex;
            t->mipcount = 1;
            t->psm = t->uppsm = 0;
            t->tcc = 1;
            p->path = path;
            p->tid = tid;
            p->geom = g;
            memcpy(p->aspect, aspect, sizeof(aspect));
            p->mtl = nw_previews_material(g->mtl, tid);
            SDL_SetAtomicInt(&p->state, NW_PREVIEW_WAITING);
        }
    }
}

static void nw_previews_panel(int level, const NwPreview *p, const struct nugspline_s *spl, const struct nuvec_s *pad)
{
    const struct nuvec_s *spot = (const struct nuvec_s *)(spl->pts + nw_previews_spot[p - nw_previews[level]] * spl->ptsize);
    struct nuvec_s pos = { spot->x, spot->y + NW_PREVIEWS_BOSS_LIFT, spot->z };
    float dx = pad->x - pos.x, dy = pad->y + 1.0f - pos.y, dz = pad->z - pos.z;
    u16 xrot = (u16)(panel_head_yrot - NuAtan2D(dy, NuFsqrt(dx * dx + dz * dz)));
    u16 yrot = (u16)(panel_head_xrot + NuAtan2D(dx, dz));
    float s = nw_previews_boss_scale * NW_PREVIEWS_BOSS_SCALE;
    struct objtab_s *view = &ObjTab[NW_PREVIEWS_VIEW + level], *screen = &ObjTab[NW_PREVIEWS_SCREEN];
    p->geom->mtl = p->mtl;
    Draw3DObject(NW_PREVIEWS_VIEW + level, &pos, xrot, yrot, 0, s, s, s, view->obj.scene, view->obj.special, 0);
    Draw3DObject(NW_PREVIEWS_SCREEN, &pos, xrot, yrot, 0, s, s, s, screen->obj.scene, screen->obj.special, 0);
}

static void nw_previews_boss(void)
{
    bool near = Hub >= 0 && Hub < NW_PREVIEWS_ROOMS && HubLevel == NW_PREVIEWS_BOSS;
    if (near && Hub != nw_previews_boss_room) {
        nw_previews_boss_room = Hub;
        nw_previews_boss_scale = 0.0f;
    }
    int room = nw_previews_boss_room;
    int level = room >= 0 ? HData[room].level[NW_PREVIEWS_BOSS] : -1;
    if (level < 0 || level >= NW_PREVIEWS_LEVELS) {
        return;
    }
    NwPreview *arena = &nw_previews[level][NW_PREVIEW_ARENA], *fighter = &nw_previews[level][NW_PREVIEW_FIGHTER];
    if (near) {
        nw_previews_want(arena);
        nw_previews_want(fighter);
    }
    s32 i_spl = HData[room].i_spl[0];
    const struct nugspline_s *spl = i_spl >= 0 ? SplTab[i_spl].spl : NULL;
    if (!spl || !player) {
        return;
    }
    const struct nuvec_s *pad = (const struct nuvec_s *)(spl->pts + (NW_PREVIEWS_BOSS * 2 + 2) * spl->ptsize);
    float dx = player->obj.pos.x - pad->x, dz = player->obj.pos.z - pad->z, d2 = dx * dx + dz * dz;
    float leave = FINISHRADIUSHUB * NW_PREVIEWS_BOSS_LEAVE;
    if (!near || !HubLevel_available || d2 > leave * leave) {
        nw_previews_boss_on = false;
    } else if (d2 < FINISHRADIUSHUB * FINISHRADIUSHUB) {
        nw_previews_boss_on = true;
    }
    bool ready = nw_previews_ready(arena) && nw_previews_ready(fighter);
    float target = ready && nw_previews_boss_on ? 1.0f : 0.0f;
    nw_previews_boss_scale = target > nw_previews_boss_scale
                                 ? SDL_min(target, nw_previews_boss_scale + NW_PREVIEWS_BOSS_STEP)
                                 : SDL_max(target, nw_previews_boss_scale - NW_PREVIEWS_BOSS_STEP);
    if (!ready || nw_previews_boss_scale <= 0.0f) {
        return;
    }
    struct numtl_s *retail = arena->geom->mtl;
    nw_previews_panel(level, arena, spl, pad);
    nw_previews_panel(level, fighter, spl, pad);
    arena->geom->mtl = retail;
}

void nw_previews_draw(bool on)
{
    if (!on) {
        if (nw_previews_geom_shown) {
            nw_previews_geom_shown->mtl = nw_previews_retail;
            nw_previews_geom_shown = NULL;
        }
        if (nw_profile.level_previews && Level == NW_PREVIEWS_HUB) {
            nw_previews_boss();
        }
        return;
    }
    if (!nw_profile.level_previews || Level != NW_PREVIEWS_HUB) {
        return;
    }
    nw_previews_poll();
    int level = hubleveltext_level;
    if (level < 0 || level >= NW_PREVIEWS_LEVELS) {
        return;
    }
    NwPreview *p = &nw_previews[level][NW_PREVIEW_LEVEL];
    nw_previews_want(p);
    if (nw_previews_ready(p)) {
        nw_previews_geom_shown = p->geom;
        nw_previews_retail = p->geom->mtl;
        p->geom->mtl = p->mtl;
    }
}

void nw_previews_release(void)
{
    if (nw_previews_thread) {
        SDL_WaitThread(nw_previews_thread, NULL);
        nw_previews_thread = NULL;
    }
    nw_previews_loading = NULL;
    for (int i = 0; i < NW_PREVIEWS_LEVELS; i++) {
        for (int kind = 0; kind < NW_PREVIEW_KINDS; kind++) {
            NwPreview *p = &nw_previews[i][kind];
            if (p->gpu) {
                nw_tex_free(&p->gpu->tex);
                SDL_free(p->gpu);
            }
            SDL_free(p->path);
            memset(p, 0, sizeof(*p));
        }
    }
    nw_previews_boss_room = -1;
    nw_previews_boss_scale = 0.0f;
    nw_previews_boss_on = false;
}
