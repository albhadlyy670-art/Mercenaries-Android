#include "gameplay/props.h"

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "nu_types.h"
#include "game/gametypes.h"
#include "nu3d/nugobj.h"
#include "nu_port.h"
#include "platform/log.h"

extern struct gtimer_s GlobalTimer;
int NuRndrGScnObj(struct nugobj_s *gobj, struct numtx_s *wm);

/* own mtx + gobj per object: interpolation keys on them */
typedef struct NwPropsState {
    const NwProps *props;
    NwScene scene;
    bool built, failed;
    int *first;           /* per mesh: first part */
    int *phase;           /* per material, -1: no blink */
    struct numtl_s **mtl;
    NwGpuMesh **lit, **dim;
    int nparts;
    struct numtx_s *mtx;
    struct nugobj_s *gobj;
    struct nugeom_s *geoms; /* NW_SCENE_PARTS per object */
} NwPropsState;

static NwPropsState nw_props;

static void nw_props_drop(NwPropsState *st)
{
    for (int k = 0; k < st->nparts; k++) {
        nw_scene_gpu_swap(&st->lit[k], NULL);
        nw_scene_gpu_swap(&st->dim[k], NULL);
    }
    for (uint32_t k = 0; st->mtl && k < st->scene.nmaterials; k++) {
        st->mtl[k] = NULL;
    }
    st->built = st->failed = false;
}

void nw_props_release(void)
{
    nw_props_drop(&nw_props);
}

static void nw_props_forget(NwPropsState *st)
{
    nw_props_drop(st);
    nw_scene_free(&st->scene);
    SDL_free(st->first);
    SDL_free(st->phase);
    SDL_free(st->mtl);
    SDL_free(st->lit);
    SDL_free(st->dim);
    SDL_free(st->mtx);
    SDL_free(st->gobj);
    SDL_free(st->geoms);
    SDL_zerop(st);
}

static bool nw_props_read(NwPropsState *st, const NwProps *p)
{
    nw_props_forget(st);
    st->props = p;
    if (!nw_scene_read(&st->scene, p->scene, p->size)) {
        return false;
    }
    const NwScene *s = &st->scene;
    st->first = SDL_calloc(s->nmeshes + 1, sizeof(*st->first));
    for (uint32_t k = 0; st->first && k < s->nmeshes; k++) {
        st->first[k] = st->nparts;
        st->nparts += (int)s->mesh[k].nparts;
    }
    st->phase = SDL_calloc(s->nmaterials + 1, sizeof(*st->phase));
    st->mtl = SDL_calloc(s->nmaterials + 1, sizeof(*st->mtl));
    st->lit = SDL_calloc((size_t)st->nparts + 1, sizeof(*st->lit));
    st->dim = SDL_calloc((size_t)st->nparts + 1, sizeof(*st->dim));
    st->mtx = SDL_calloc(s->nobjects + 1, sizeof(*st->mtx));
    st->gobj = SDL_calloc(s->nobjects + 1, sizeof(*st->gobj));
    st->geoms = SDL_calloc((size_t)s->nobjects * NW_SCENE_PARTS + 1, sizeof(*st->geoms));
    if (!st->first || !st->phase || !st->mtl || !st->lit || !st->dim || !st->mtx || !st->gobj ||
        !st->geoms) {
        st->nparts = 0;
        return false;
    }
    for (uint32_t k = 0; k < s->nmaterials; k++) {
        st->phase[k] = -1;
        for (int b = 0; b < p->nblink; b++) {
            if (SDL_strcmp(s->material[k].name, p->blink[b]) == 0) {
                st->phase[k] = b;
            }
        }
    }
    return true;
}

static bool nw_props_build(NwPropsState *st, const NwProps *p)
{
    if (st->props != p && !nw_props_read(st, p)) {
        return false;
    }
    const NwScene *s = &st->scene;
    int tid[NW_SCENE_IMAGES] = { 0 };
    for (uint32_t k = 0; k < s->nmaterials; k++) {
        int image = s->material[k].image;
        if (image >= 0 && !tid[image] && !(tid[image] = nw_scene_texture(s, image))) {
            return false;
        }
        st->mtl[k] = nw_scene_mtl(image >= 0 ? tid[image] : 0);
        if (!st->mtl[k]) {
            return SDL_SetError("no material");
        }
    }
    for (uint32_t m = 0; m < s->nmeshes; m++) {
        for (uint32_t i = 0; i < s->mesh[m].nparts; i++) {
            const NwScenePart *part = &s->mesh[m].part[i];
            int k = st->first[m] + (int)i;
            /* textured: 0x80 = 1.0, untextured: 0xFF */
            int full = s->material[part->material].image >= 0 ? 100 : 200;
            nw_scene_gpu_swap(&st->lit[k], nw_scene_gpu_mesh(&part->mesh, full));
            if (!st->lit[k]) {
                return SDL_SetError("no mesh");
            }
            if (st->phase[part->material] >= 0) {
                nw_scene_gpu_swap(&st->dim[k], nw_scene_gpu_mesh(&part->mesh, full * p->dim / 100));
                if (!st->dim[k]) {
                    return SDL_SetError("no mesh");
                }
            }
        }
    }
    return true;
}

/* NULL: failed this level */
static NwPropsState *nw_props_state(const NwProps *p)
{
    NwPropsState *st = &nw_props;
    if (st->failed && st->props == p) {
        return NULL;
    }
    if (!st->built || st->props != p) {
        if (!nw_props_build(st, p)) {
            nw_log_warn(NW_LOG_GAME, "props: %s", SDL_GetError());
            nw_props_drop(st);
            st->failed = true;
            return NULL;
        }
        st->built = true;
    }
    return st;
}

void nw_props_draw(const NwProps *p)
{
    NwPropsState *st = p ? nw_props_state(p) : NULL;
    if (!st) {
        return;
    }
    uint32_t step = GlobalTimer.frame / (uint32_t)SDL_max(1, p->blink_ms * nw_hz / 1000);
    const NwScene *s = &st->scene;
    for (uint32_t o = 0; o < s->nobjects; o++) {
        const NwSceneObject *obj = &s->object[o];
        const NwSceneMesh *m = &s->mesh[obj->mesh];
        struct nuvec_s min = { m->min[0], m->min[1], m->min[2] }, max = { m->max[0], m->max[1], m->max[2] };
        NwGpuMesh *meshes[NW_SCENE_PARTS];
        struct numtl_s *mtls[NW_SCENE_PARTS];
        for (uint32_t i = 0; i < m->nparts; i++) {
            int k = st->first[obj->mesh] + (int)i, phase = st->phase[m->part[i].material];
            bool lit = phase < 0 || (int)((step + (uint32_t)phase) % (uint32_t)p->nblink) < p->lit;
            meshes[i] = lit ? st->lit[k] : st->dim[k];
            mtls[i] = st->mtl[m->part[i].material];
        }
        SDL_memcpy(&st->mtx[o], obj->mtx, sizeof(st->mtx[o]));
        NuRndrGScnObj(nw_scene_gobj(&st->gobj[o], &st->geoms[(size_t)o * NW_SCENE_PARTS], meshes, mtls,
                                    (int)m->nparts, &min, &max),
                      &st->mtx[o]);
    }
}
