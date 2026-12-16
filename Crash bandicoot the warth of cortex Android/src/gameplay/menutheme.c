#include "gameplay/menutheme.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "nu_types.h"
#include "game/gametypes.h"
#include "gfx/rndr.h"
#include "nu3d/numtl.h"
#include "nu3d/nutex.h"
#include "nu_port.h"
#include "platform/log.h"

extern struct numtl_s *Font3DMtlTab[5][2];
extern struct gtimer_s GlobalTimer;

static struct {
    int scope;
    const NwMenuTheme *theme;
    bool failed;
    /* [1]: the font's material (special id 1) */
    struct numtl_s *table[NW_MENU_THEME_COLOURS][2];
} nw_menu_theme;

void nw_menu_theme_scope(bool on)
{
    nw_menu_theme.scope += on ? 1 : -1;
}

static int nw_menu_theme_luma(const uint8_t *c)
{
    return (77 * c[0] + 150 * c[1] + 29 * c[2]) >> 8;
}

/* palette copy tinted by brightness, 0: not paletted */
static int nw_menu_theme_texture(int tid, const uint8_t rgb[3])
{
    const NwGpuTex *gpu = nw_rndr_texture(tid);
    const NwTex *t = gpu ? &gpu->tex : NULL;
    if (!t || (t->ncolours != 16 && t->ncolours != 256) || !t->nlevels) {
        return 0;
    }
    uint8_t pal[256][4];
    int top = 1;
    for (uint32_t i = 0; i < t->ncolours; i++) {
        top = SDL_max(top, nw_menu_theme_luma(t->clut[i]));
    }
    for (uint32_t i = 0; i < t->ncolours; i++) {
        int l = nw_menu_theme_luma(t->clut[i]);
        for (int k = 0; k < 3; k++) {
            pal[i][k] = (uint8_t)SDL_min(255, rgb[k] * l / top);
        }
        pal[i][3] = t->clut[i][3];
    }
    size_t texels = 0;
    for (uint32_t i = 0; i < t->nlevels; i++) {
        texels += (size_t)t->levels[i].width * t->levels[i].height;
    }
    bool psmt4 = t->ncolours == 16;
    uint8_t *bits = SDL_calloc(psmt4 ? (texels + 1) / 2 : texels, 1);
    if (!bits) {
        return 0;
    }
    size_t n = 0;
    for (uint32_t i = 0; i < t->nlevels; i++) {
        const NwTexLevel *l = &t->levels[i];
        for (size_t k = 0; k < (size_t)l->width * l->height; k++, n++) {
            if (psmt4) {
                bits[n >> 1] |= (uint8_t)((l->texels[k] & 15) << (n & 1 ? 0 : 4));
            } else {
                bits[n] = l->texels[k];
            }
        }
    }
    struct nutex_s spec = { psmt4 ? 4 : 5, (int)t->levels[0].width, (int)t->levels[0].height, (int)t->nlevels, bits,
                            (int *)pal };
    int out = NuTexCreate(&spec);
    SDL_free(bits);
    return out;
}

static struct numtl_s *nw_menu_theme_material(const struct numtl_s *src, const uint8_t rgb[3])
{
    int tid = nw_menu_theme_texture(src->tid, rgb);
    if (!tid) {
        return NULL;
    }
    struct numtl_s *mtl = NuMtlCreate(1);
    mtl->attrib = src->attrib;
    mtl->ambient = src->ambient;
    mtl->diffuse = src->diffuse;
    mtl->power = src->power;
    mtl->alpha = src->alpha;
    mtl->tid = tid;
    mtl->K = src->K;
    mtl->L = src->L;
    NuMtlUpdate(mtl);
    return mtl;
}

/* colours 0 and 3: the selection flash */
struct numtl_s **nw_menu_theme_table(const NwMenuTheme *t, int colour)
{
    if (!t || !t->ncolours || nw_menu_theme.scope <= 0 || (colour != 0 && colour != 3) || !Font3DMtlTab[0][1]) {
        return NULL;
    }
    if (nw_menu_theme.theme != t) {
        nw_menu_theme_release();
        nw_menu_theme.theme = t;
    }
    if (nw_menu_theme.failed) {
        return NULL;
    }
    int k = (int)(GlobalTimer.frame / (u32)NW_HZ(5, 6) % (u32)SDL_min(t->ncolours, NW_MENU_THEME_COLOURS));
    if (!nw_menu_theme.table[k][1]) {
        nw_menu_theme.table[k][1] = nw_menu_theme_material(Font3DMtlTab[0][1], t->colour[k]);
        if (!nw_menu_theme.table[k][1]) {
            nw_log_warn(NW_LOG_GAME, "menu theme: the font's texture has no palette to colour");
            nw_menu_theme.failed = true;
            return NULL;
        }
    }
    return nw_menu_theme.table[k];
}

void nw_menu_theme_release(void)
{
    memset(nw_menu_theme.table, 0, sizeof(nw_menu_theme.table));
    nw_menu_theme.theme = NULL;
    nw_menu_theme.failed = false;
}
