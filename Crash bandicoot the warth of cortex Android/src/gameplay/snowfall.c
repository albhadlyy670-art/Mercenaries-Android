#include "gameplay/snowfall.h"

#include <stdbool.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "nu_types.h"
#include "game/cloudfx.h"
#include "nu3d/numtl.h"
#include "nu3d/nutex.h"
#include "nu_port.h"

extern struct rndrstream_s *clouds_rs;
extern struct nuvec_s D_002D3EF0; /* camera pos */
extern f32 NuTrigTable[];
extern u8 vu_load_cloud_mpg[];
extern int cut_on;
extern s32 Paused;
void cloudRender(struct nuvec_s *pos, struct nuvec_s *off, f32 size, f32 rng, s32 density, s32 maxc,
                 struct cloud_s *cl, struct numtl_s *mtl, struct nuvec_s *col);
void TextureCreate(char *name, struct numtl_s **mtl, struct nutex_s **tid);
void NuMemFreeFn(void *ptr, void *src, s32 id);

#define NW_SNOWFALL_SEED 0x5E450

static struct {
    const NwSnowfall *ready;
    struct numtl_s *mtl;
    struct cloud_s flakes[NW_SNOWFALL_FLAKES];
    struct nuvec_s off[NW_SNOWFALL_LAYERS];
    float phase[NW_SNOWFALL_LAYERS][3], rate[NW_SNOWFALL_LAYERS][3];
} nw_snowfall;

void nw_snowfall_release(void)
{
    nw_snowfall.ready = NULL;
    nw_snowfall.mtl = NULL;
}

/* own RNG: NuFloatRand bunched the flakes in a corner */
static void nw_snowfall_init(const NwSnowfall *d)
{
    Uint64 seed = NW_SNOWFALL_SEED;
    for (int i = 0; i < d->flakes; i++) {
        nw_snowfall.flakes[i].x = (s16)((SDL_randf_r(&seed) * 2.0f - 1.0f) * d->range * 16.0f);
        nw_snowfall.flakes[i].y = (s16)((SDL_randf_r(&seed) * 2.0f - 1.0f) * d->range * 16.0f);
        nw_snowfall.flakes[i].z = (s16)((SDL_randf_r(&seed) * 2.0f - 1.0f) * d->range * 16.0f);
    }
    for (int n = 0; n < NW_SNOWFALL_LAYERS; n++) {
        nw_snowfall.off[n].x = SDL_randf_r(&seed);
        nw_snowfall.off[n].y = SDL_randf_r(&seed);
        nw_snowfall.off[n].z = SDL_randf_r(&seed);
        for (int k = 0; k < 3; k++) {
            nw_snowfall.phase[n][k] = (float)SDL_rand_r(&seed, 0x10000);
            nw_snowfall.rate[n][k] = (float)(SDL_rand_r(&seed, 0x100) + 0x80);
        }
    }
    struct nutex_s *tex = NULL;
    TextureCreate("stuff\\cloudslo.bmp", &nw_snowfall.mtl, &tex);
    if (nw_snowfall.mtl) {
        nw_snowfall.mtl->attrib.alpha = 2;
        nw_snowfall.mtl->attrib.zmode = 1;
        nw_snowfall.mtl->sort_pri = 0x7D00;
        NuMtlUpdateEx(nw_snowfall.mtl, 1);
        nw_snowfall.mtl->rs.mpg = vu_load_cloud_mpg;
    }
    if (tex) {
        if (tex->bits) {
            NuMemFreeFn(tex->bits, ".\\cloudfx.c", 0x6C);
        }
        NuMemFreeFn(tex, ".\\cloudfx.c", 0x6D);
    }
    nw_snowfall.ready = d;
}

static float nw_snowfall_wrap(float v)
{
    while (v > 1.0f) {
        v -= 2.0f;
    }
    while (v < -1.0f) {
        v += 2.0f;
    }
    return v;
}

void nw_snowfall_draw(const NwSnowfall *d)
{
    if (!d || !d->layers || cut_on || !clouds_rs) {
        return;
    }
    if (nw_snowfall.ready != d) {
        nw_snowfall_init(d);
    }
    if (!nw_snowfall.mtl) {
        return;
    }
    float step = NW_HZ(1.0f, 50.0f / 60.0f);
    struct nuvec_s col = { d->colour[0], d->colour[1], d->colour[2] };
    for (int i = 0; i < d->layers; i++) {
        float *off[3] = { &nw_snowfall.off[i].x, &nw_snowfall.off[i].y, &nw_snowfall.off[i].z };
        for (int k = 0; k < 3; k++) {
            if (!Paused) {
                nw_snowfall.phase[i][k] = SDL_fmodf(nw_snowfall.phase[i][k] + nw_snowfall.rate[i][k] * step, 65536.0f);
                *off[k] += (NuTrigTable[(int)nw_snowfall.phase[i][k] & 0xFFFF] * d->sway +
                            (k == 1 ? d->fall : 0.0f)) *
                           step;
            }
            *off[k] = nw_snowfall_wrap(*off[k]);
        }
        cloudRender(&D_002D3EF0, &nw_snowfall.off[i], d->size, d->range, (s32)d->density,
                    d->flakes, nw_snowfall.flakes, nw_snowfall.mtl, &col);
    }
}
