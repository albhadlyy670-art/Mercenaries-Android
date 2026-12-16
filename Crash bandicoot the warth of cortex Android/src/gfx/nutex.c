/* NuTexCreateNative override (port/units.toml): retail's TexList slot over the record, which stays in place. */
#include <stddef.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gfx/rndr.h"
#include "nu3d/nutex.h"
#include "nucore/nuerror.h"

#define nutex_srcfile "..\\nu2crash.ps2\\nu3d\\nutex.c"
#define NUTEX_VALID 0x10000

extern struct nutexslot_s *tinfo;
#define TexList tinfo
extern int tpid;
#define nutex_cnt tpid
extern int tex_allocmax;
#define nutex_max tex_allocmax
extern int nutex_alloc_cnt;

static int NuTexFindFreeSlot(void)
{
    int start = nutex_cnt;
    while (TexList[nutex_cnt].flags & NUTEX_VALID) {
        nutex_cnt++;
        if (start == nutex_cnt) {
            return -1;
        }
        if (nutex_cnt >= nutex_max) {
            nutex_cnt = 0;
        }
    }
    nutex_alloc_cnt++;
    return nutex_cnt;
}

static int nw_rd32(const uint8_t *p)
{
    int v;
    memcpy(&v, p, 4);
    return v;
}

static int nw_rd16(const uint8_t *p)
{
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}

static int nw_log2(int size)
{
    int shift = 0;
    for (; size >= 2; size >>= 1) {
        shift++;
    }
    return shift;
}

int NuTexCreateNative(void *data)
{
    return nw_tex_create_native(data, NULL, NULL);
}

/* An unknown header version takes a slot it never marks valid, as retail. */
int nw_tex_create_native(void *data, NwTexRecolour recolour, const void *user)
{
    const uint8_t *hdr = data;
    int slot = NuTexFindFreeSlot();
    int version = nw_rd16(hdr + 2);
    if (slot < 0 || version > 1) {
        return 0;
    }
    struct nutexslot_s *entry = &TexList[slot];
    struct nups2tex_s *ps2tex = &entry->ps2tex;
    entry->valid = 1;
    entry->native = 1;
    entry->type = hdr[12];
    entry->width = version ? nw_rd16(hdr) : nw_rd32(hdr);
    entry->height = version ? nw_rd16(hdr + 4) : nw_rd32(hdr + 4);
    entry->bits = 0;
    entry->pal = 0;
    memset(ps2tex, 0, sizeof(*ps2tex));
    ps2tex->mipcount = version ? hdr[15] & 0x7F : hdr[14];
    ps2tex->psm = hdr[13];
    ps2tex->uppsm = version ? hdr[14] : hdr[13];
    ps2tex->tcc = version ? hdr[15] >> 7 : hdr[15];
    ps2tex->gsused = nw_rd32(hdr + 8);
    entry->mmcnt = ps2tex->mipcount - 1;
    uint8_t *chunk = (uint8_t *)data + 16;
    if (entry->type >= 4 && entry->type < 8) {
        ps2tex->paldata = chunk + 16;
        ps2tex->palsize = nw_rd32(chunk + 4);
        ps2tex->cbw = nw_rd32(chunk + 8);
        ps2tex->cpsm = nw_rd32(chunk + 12);
        ps2tex->palstreamsize = nw_rd32(chunk) - 16;
        chunk += nw_rd32(chunk);
    }
    int head = version ? 20 : 16;
    if (ps2tex->mipcount > (int)(sizeof(ps2tex->mipdata) / sizeof(ps2tex->mipdata[0]))) {
        NuErrorProlog(nutex_srcfile, 0)("texture %d: %d mip levels", slot + 1, ps2tex->mipcount);
    }
    for (int level = 0; level < ps2tex->mipcount; level++) {
        int size = nw_rd32(chunk), pad = nw_rd32(chunk + head - 4);
        if (size < head || pad < 0 || size > INT32_MAX - pad) {
            NuErrorProlog(nutex_srcfile, 0)("texture %d: mip level %d of %d bytes", slot + 1, level, size);
        }
        ps2tex->mipdata[level] = chunk + pad + head;
        ps2tex->upsize[level] = nw_rd32(chunk + 4);
        ps2tex->tbw[level] = nw_rd32(chunk + 8);
        ps2tex->dbw[level] = nw_rd32(chunk + (version ? 12 : 8));
        ps2tex->reqsize[level] = size - head;
        chunk += size + pad;
    }
    ps2tex->tw = nw_log2(entry->width);
    ps2tex->th = nw_log2(entry->height);

    NwGpuTex *gpu = SDL_calloc(1, sizeof(*gpu));
    if (!gpu || !nw_tex_decode(&gpu->tex, data, (size_t)(chunk - (uint8_t *)data))) {
        NuErrorProlog(nutex_srcfile, 0)("texture %d: %s", slot + 1, gpu ? SDL_GetError() : "out of memory");
    }
    if (recolour) {
        recolour(&gpu->tex, user);
    }
    nw_ps2tx_set(ps2tex, gpu);
    return slot + 1;
}

bool nw_tex_recolour(int tid, NwTexRecolour recolour, const void *user)
{
    const NwGpuTex *old = nw_rndr_texture(tid);
    if (!old) {
        return false;
    }
    NwGpuTex *gpu = SDL_calloc(1, sizeof(*gpu));
    if (!gpu) {
        return false;
    }
    gpu->tex = old->tex;
    for (uint32_t i = 0; i < gpu->tex.nlevels; i++) {
        const NwTexLevel *l = &old->tex.levels[i];
        size_t n = (size_t)l->width * l->height * (old->tex.ncolours ? 1 : 4);
        gpu->tex.levels[i].texels = SDL_malloc(n);
        if (!gpu->tex.levels[i].texels) {
            for (uint32_t k = i + 1; k < NW_TEX_LEVELS; k++) {
                gpu->tex.levels[k].texels = NULL;
            }
            nw_tex_free(&gpu->tex);
            SDL_free(gpu);
            return false;
        }
        memcpy(gpu->tex.levels[i].texels, l->texels, n);
    }
    recolour(&gpu->tex, user);
    nw_ps2tx_set(&TexList[tid - 1].ps2tex, gpu);
    return true;
}
