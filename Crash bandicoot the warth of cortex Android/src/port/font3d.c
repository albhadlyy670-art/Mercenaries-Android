/* Text3D override: the pad buttons' glyph codes (x o s t, the port's q r u v for L1 R1 L2 R2) draw as prompts. */
#include "port/font3d.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "game/font3d.h"
#include "game/gametypes.h"
#include "gameplay/holiday.h"
#include "gfx/interp.h"
#include "gfx/rndr.h"
#include "nu3d/nugobj.h"
#include "nu3d/nugscn.h"
#include "nu3d/numtl.h"
#include "nu3d/nustream.h"
#include "nu3d/nutex.h"
#include "numath/numtx.h"
#include "platform/log.h"
#include "port/rev.h"

extern struct font3dobj_s Font3DObjTab[];
extern struct font3dtab_s Font3DTab[];
extern struct font3djchar_s Font3DAccentTab[];
extern signed char Font3DRemap[];
extern struct numtl_s *Font3DMtlTab[5][2];
extern s32 font3d_initialised;
extern struct objtab_s ObjTab[201];
extern struct game_s Game;
extern struct nugscn_s *font3d_scene;
extern f32 font3d_dx, font3d_dy;
extern f32 font3d_xleft, font3d_xright, font3d_xmid;
extern f32 font3d_ytop, font3d_ybottom, font3d_ymid;
extern f32 FONT3D_JSCALEDX, FONT3DYMUL, FONT3DSIZE;
extern f32 PANEL3DMULX, PANEL3DMULY;
extern struct numtl_s **nurndr_forced_mtl_table;

s32 RemapAccentedCharacter(char *c);
s32 CombinationCharacterBD(char c0, char c1);
s32 CombinationCharacterBC(char c0, char c1);
s32 DrawPanel3DObject(s32 i, f32 x, f32 y, f32 z, f32 sx, f32 sy, f32 sz, s32 a1, s32 a2, s32 rot, void *scene,
                      void *special, s32 last);
void DrawPanel3DCharacter(s32 i, f32 x, f32 y, f32 z, f32 sx, f32 sy, f32 sz, s32 a1, s32 a2, s32 a3, s32 action,
                          f32 anim_time, s32 last);

/* build/gen/prompts.c: assets/prompts/<name>.png. */
struct nw_embed_file {
    const char *name;
    const unsigned char *data;
    size_t size;
};
extern const struct nw_embed_file nw_prompt_icons[];
extern const size_t nw_prompt_icons_count;

#define NW_FONT3D_ICONS 64
/* Icon scale over the cross model's extent (about two letters wide) and the letter cells it takes. */
#define NW_FONT3D_ICON_SCALE 1.5f
#define NW_FONT3D_ICON_CELLS 2.0f

static SDL_SpinLock nw_font3d_lock;
static bool nw_font3d_handed;
static NwPrompts nw_font3d_next, nw_font3d_glyphs;
static struct {
    char name[32];
    struct numtl_s *mtl;
} nw_font3d_icons[NW_FONT3D_ICONS];
static int nw_font3d_nicons;
static struct numtl_s *nw_font3d_grey[2]; /* forced table: the letters' special_id 1 */

/* This frame's and the last frame's strings, for stable interpolation keys. */
#define NW_FONT3D_TEXTS 256
typedef struct NwFont3DText {
    const void *site;
    uint32_t hash;
    uint32_t id;
    f32 x, y;
    bool taken;
} NwFont3DText;
static struct {
    uint32_t frame, ids;
    int cur, n[2];
    NwFont3DText text[2][NW_FONT3D_TEXTS];
} nw_font3d_texts;

void nw_font3d_prompts(const NwPrompts *p)
{
    SDL_LockSpinlock(&nw_font3d_lock);
    nw_font3d_next = *p;
    nw_font3d_handed = true;
    SDL_UnlockSpinlock(&nw_font3d_lock);
}

/* The glyph's target, -1 none; the Japanese build's text keeps retail's. */
static int nw_font3d_target(char c)
{
    if (Game.language == 0x63) {
        return -1;
    }
    switch (c) {
    case 'x': return 0;
    case 'o': return 1;
    case 's': return 2;
    case 't': return 3;
    case 'q': return 4;
    case 'r': return 5;
    case 'u': return 6;
    case 'v': return 7;
    default: return -1;
    }
}

/* The PNG as a type 3 bitmap (A, B, G, R), blended over everything, unlit. */
static struct numtl_s *nw_font3d_icon(const char *name)
{
    for (int i = 0; i < nw_font3d_nicons; i++) {
        if (strcmp(nw_font3d_icons[i].name, name) == 0) {
            return nw_font3d_icons[i].mtl;
        }
    }
    if (nw_font3d_nicons == NW_FONT3D_ICONS) {
        return NULL;
    }
    int n = nw_font3d_nicons++;
    SDL_strlcpy(nw_font3d_icons[n].name, name, sizeof(nw_font3d_icons[n].name));
    nw_font3d_icons[n].mtl = NULL;
    const struct nw_embed_file *file = NULL;
    for (size_t i = 0; i < nw_prompt_icons_count && !file; i++) {
        file = strcmp(nw_prompt_icons[i].name, name) == 0 ? &nw_prompt_icons[i] : NULL;
    }
    SDL_IOStream *io = file ? SDL_IOFromConstMem(file->data, file->size) : NULL;
    SDL_Surface *png = io ? SDL_LoadPNG_IO(io, true) : NULL;
    SDL_Surface *abgr = png ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_ABGR32) : NULL;
    SDL_DestroySurface(png);
    if (!abgr || abgr->pitch != abgr->w * 4) {
        nw_log_warn(NW_LOG_LOAD, "prompts: icon %s: %s", name, file ? SDL_GetError() : "not in assets/prompts");
        SDL_DestroySurface(abgr);
        return NULL;
    }
    struct nutex_s tex = { 3, abgr->w, abgr->h, 1, abgr->pixels, NULL };
    struct numtl_s *mtl = NuMtlCreate(1);
    mtl->diffuse.r = 1.0f;
    mtl->diffuse.g = 1.0f;
    mtl->diffuse.b = 1.0f;
    mtl->alpha = 0.999f;
    mtl->attrib.cull = 2;
    mtl->attrib.zmode = 3;
    mtl->attrib.alpha = 1;
    mtl->attrib.lighting = 2;
    mtl->attrib.colour = 1;
    mtl->tid = NuTexCreate(&tex);
    NuMtlUpdate(mtl);
    SDL_DestroySurface(abgr);
    return nw_font3d_icons[n].mtl = mtl;
}

void nw_font3d_release(void)
{
    nw_font3d_nicons = 0;
    nw_font3d_grey[1] = NULL;
}

/* The menu entries' colour 2 at half its brightness. */
static struct numtl_s **nw_font3d_grey_table(void)
{
    struct numtl_s *src = Font3DMtlTab[2][1];
    if (!nw_font3d_grey[1] && src) {
        struct numtl_s *mtl = NuMtlCreate(1);
        f32 l = (src->diffuse.r * 0.3f + src->diffuse.g * 0.59f + src->diffuse.b * 0.11f) * 0.5f;
        mtl->attrib = src->attrib;
        mtl->ambient = src->ambient;
        mtl->diffuse.r = l;
        mtl->diffuse.g = l;
        mtl->diffuse.b = l;
        mtl->power = src->power;
        mtl->alpha = src->alpha;
        mtl->tid = src->tid;
        mtl->K = src->K;
        mtl->L = src->L;
        NuMtlUpdate(mtl);
        nw_font3d_grey[1] = mtl;
    }
    return nw_font3d_grey[1] ? nw_font3d_grey : NULL;
}

/* The last frame's id of this string: same caller, same text nearest, else any text within reach. */
static uint32_t nw_font3d_text(const void *site, const char *txt, f32 x, f32 y, f32 reach)
{
    uint32_t frame = nw_interp_frame();
    if (frame != nw_font3d_texts.frame) {
        nw_font3d_texts.cur ^= 1;
        nw_font3d_texts.n[nw_font3d_texts.cur] = 0;
        if (frame != nw_font3d_texts.frame + 1) {
            nw_font3d_texts.n[nw_font3d_texts.cur ^ 1] = 0;
        }
        nw_font3d_texts.frame = frame;
    }
    uint32_t hash = 2166136261u;
    for (const char *s = txt; *s; s++) {
        hash = (hash ^ (unsigned char)*s) * 16777619u;
    }
    NwFont3DText *prev = nw_font3d_texts.text[nw_font3d_texts.cur ^ 1], *best = NULL;
    f32 bestd = 0.0f;
    for (int i = 0; i < nw_font3d_texts.n[nw_font3d_texts.cur ^ 1]; i++) {
        NwFont3DText *p = &prev[i];
        f32 d = (p->x - x) * (p->x - x) + (p->y - y) * (p->y - y);
        bool same = p->hash == hash;
        if (p->taken || p->site != site || (!same && d > reach * reach)) {
            continue;
        }
        bool bestsame = best && best->hash == hash;
        if (!best || (same && !bestsame) || (same == bestsame && d < bestd)) {
            best = p;
            bestd = d;
        }
    }
    uint32_t id;
    if (best) {
        best->taken = true;
        id = best->id;
    } else {
        id = ++nw_font3d_texts.ids;
    }
    int n = nw_font3d_texts.n[nw_font3d_texts.cur];
    if (n < NW_FONT3D_TEXTS) {
        nw_font3d_texts.text[nw_font3d_texts.cur][n] = (NwFont3DText){ site, hash, id, x, y, false };
        nw_font3d_texts.n[nw_font3d_texts.cur] = n + 1;
    }
    return id;
}

/* In letters; 0 for another character. */
static f32 nw_font3d_width(char c)
{
    int t = nw_font3d_target(c);
    if (t < 0) {
        return 0.0f;
    }
    const NwPromptGlyph *g = &nw_font3d_glyphs.glyph[t];
    if (g->icon[0] && nw_font3d_icon(g->icon)) {
        return NW_FONT3D_ICON_CELLS;
    }
    if (g->text[0]) {
        f32 w = 0.0f;
        for (const char *s = g->text; *s; s++) {
            w += *s == ':' || *s == '.' ? 0.5f : 1.0f;
        }
        return w;
    }
    return 1.0f;
}

static bool nw_font3d_subtitle_marks;

bool nw_font3d_subtitle_punctuation(bool enabled)
{
    bool previous = nw_font3d_subtitle_marks;
    nw_font3d_subtitle_marks = enabled;
    return previous;
}

static s32 nw_font3d_remap(char c)
{
    return Font3DRemap[nw_rev ? (unsigned char)c : (int)c];
}

/* Retail's draw of a Font3DTab letter (or button) in the cell at x. */
static void nw_font3d_letter(char c, f32 x, f32 y, f32 z, f32 dx, f32 scalex, f32 scaley, f32 scalez)
{
    s32 idx = nw_font3d_remap(c);
    if (idx == -1) {
        return;
    }
    f32 f = c == 'x' || c == 't' || c == 'o' || c == 's' ? 1.0f : 4.0f;
    f32 x0 = c == ':' || c == '.' ? x - dx * 0.25f : x;
    DrawPanel3DObject(-1, x0, y, z, FONT3DSIZE * scalex, FONT3DSIZE * scaley, (FONT3DSIZE * scalez) * f, 0, 0, 0,
                      font3d_scene, Font3DTab[idx].obj.special, 1);
}

/* The icon as a square on the cross model's extent, under DrawPanel3DObject's matrix. */
/* Some discs omit '!'. Reuse the question mark's dot, extending its middle into a stem. */
static void nw_font3d_exclamation(f32 x, f32 y, f32 z, f32 scalex, f32 scaley, f32 scalez, bool inverted)
{
    s32 idx = nw_font3d_remap('?');
    if (idx < 0) return;
    struct nugobj_s *question = font3d_scene->gobjs[Font3DTab[idx].obj.special->instance->objid];
    f32 height = question->max.y - question->min.y;
    f32 cut = question->min.y + height * 0.30f;
    f32 low = question->max.y, high = question->min.y;
    f32 left = question->max.x, right = question->min.x;
    for (struct nugeom_s *g = question->geom; g; g = g->next) {
        const NwGpuMesh *gpu = g->dmastream;
        if (!gpu) continue;
        for (u32 i = 0; i < gpu->mesh.nverts; i++) {
            f32 py = gpu->mesh.verts[i].pos[1];
            if (py < cut) {
                low = SDL_min(low, py);
                high = SDL_max(high, py);
                left = SDL_min(left, gpu->mesh.verts[i].pos[0]);
                right = SDL_max(right, gpu->mesh.verts[i].pos[0]);
            }
        }
    }
    if (high <= low) return;
    f32 middle = (low + high) * 0.5f;
    f32 bottom = high + height * 0.06f;
    f32 extension = question->max.y - bottom - (high - low);
    struct nuvec_s scale = { FONT3DSIZE * scalex, FONT3DSIZE * scaley, FONT3DSIZE * scalez * 4.0f };
    struct numtx_s m;
    NuMtxSetScale(&m, &scale);
    m._30 = x * PANEL3DMULX;
    m._31 = y * PANEL3DMULY;
    m._32 = z;
    NuRndrSetLocalMtx(&m, 2);
    NwInterpScope scope = nw_interp_begin(&m, question, &m, height * scale.y);
    for (int stem = 0; stem < 2; stem++) {
        u32 geom = 0;
        for (struct nugeom_s *g = question->geom; g; g = g->next, geom++) {
            const NwGpuMesh *gpu = g->dmastream;
            if (!gpu) continue;
            const NwVifMesh *mesh = &gpu->mesh;
            f32 tex_low_y = question->max.y, tex_high_y = question->min.y;
            f32 tex_low = 0, tex_high = 0;
            if (g->mtl->special_id == 1) {
                for (u32 j = 0; j < mesh->nverts; j++) {
                    const NwVifVertex *v = &mesh->verts[j];
                    if (v->pos[1] < tex_low_y) {
                        tex_low_y = v->pos[1];
                        tex_low = v->tex[1];
                    }
                    if (v->pos[1] > tex_high_y) {
                        tex_high_y = v->pos[1];
                        tex_high = v->tex[1];
                    }
                }
            }
            u32 count = 0;
            for (u32 t = 0; t < mesh->ntris; t++) {
                const u32 *tri = &mesh->tris[t * 3];
                if (mesh->verts[tri[0]].pos[1] < cut && mesh->verts[tri[1]].pos[1] < cut &&
                    mesh->verts[tri[2]].pos[1] < cut) count += 3;
            }
            if (!count) continue;
            struct numtl_s *mtl = g->mtl;
            if (nurndr_forced_mtl_table && mtl->special_id && nurndr_forced_mtl_table[mtl->special_id]) {
                mtl = nurndr_forced_mtl_table[mtl->special_id];
            }
            for (u32 pass = 0; mtl; mtl = mtl->next, pass++) {
                nw_interp_at(stem, geom, pass);
                NuRndrStreamAddMtl(&mtl->rs, mtl);
                NwVuSpriteVertex *v;
                nw_rndr_verts(&mtl->rs, NW_VERTS_TRIS, count, &v);
                for (u32 t = 0; t < mesh->ntris; t++) {
                    const u32 *tri = &mesh->tris[t * 3];
                    if (mesh->verts[tri[0]].pos[1] >= cut || mesh->verts[tri[1]].pos[1] >= cut ||
                        mesh->verts[tri[2]].pos[1] >= cut) continue;
                    for (int k = 0; k < 3; k++, v++) {
                        const NwVifVertex *src = &mesh->verts[tri[k]];
                        memcpy(v->pos, src->pos, sizeof(v->pos));
                        for (int j = 0; j < 4; j++) v->tex[j] = src->tex[j];
                        memcpy(v->col, src->col, sizeof(v->col));
                        if (stem) v->pos[1] += bottom - low + (src->pos[1] > middle ? extension : 0);
                        if (inverted) {
                            v->pos[0] = left + right - v->pos[0];
                            v->pos[1] = question->min.y + question->max.y - v->pos[1];
                        }
                        /* Sample the font's full vertical gradient, rather than stretching the dot's colour. */
                        if (tex_high_y > tex_low_y) {
                            f32 t = SDL_clamp((v->pos[1] - tex_low_y) / (tex_high_y - tex_low_y), 0.0f, 1.0f);
                            v->tex[1] = tex_low + (tex_high - tex_low) * t;
                        }
                    }
                }
            }
        }
    }
    nw_interp_end(scope);
}

/* The icon as a square on the cross model's extent, under DrawPanel3DObject's matrix. */
static void nw_font3d_quad(struct numtl_s *mtl, f32 x, f32 y, f32 z, f32 scalex, f32 scaley)
{
    struct nuvec_s lo = { -1.0f, -1.0f, 0.0f }, hi = { 1.0f, 1.0f, 0.0f };
    s32 cross = Font3DRemap['x'];
    struct nuspecial_s *special = cross != -1 ? Font3DTab[cross].obj.special : NULL;
    if (special) {
        struct nugobj_s *gobj = font3d_scene->gobjs[special->instance->objid];
        lo = gobj->min;
        hi = gobj->max;
    }
    f32 cx = (lo.x + hi.x) * 0.5f, cy = (lo.y + hi.y) * 0.5f;
    f32 half = SDL_max(hi.x - lo.x, hi.y - lo.y) * 0.5f * NW_FONT3D_ICON_SCALE;
    struct nuvec_s s = { FONT3DSIZE * scalex, FONT3DSIZE * scaley, 1.0f };
    struct numtx_s m;
    struct nuvtx_tc1_s v[4];
    NuMtxSetScale(&m, &s);
    m._30 = x * PANEL3DMULX;
    m._31 = y * PANEL3DMULY;
    m._32 = z;
    memset(v, 0, sizeof(v));
    for (int k = 0; k < 4; k++) {
        v[k].pnt.x = cx + (k & 1 ? half : -half);
        v[k].pnt.y = cy + (k & 2 ? -half : half);
        v[k].tc[0] = (f32)(k & 1);
        v[k].tc[1] = (f32)(k >> 1);
        v[k].diffuse = (s32)0x80808080;
    }
    NuRndrStreamAddMtl(&mtl->rs, mtl);
    nw_rndr_strip(v, 4, &m, &mtl->rs);
}

static void nw_font3d_glyph(char c, f32 x, f32 y, f32 z, f32 dx, f32 scalex, f32 scaley, f32 scalez)
{
    const NwPromptGlyph *g = &nw_font3d_glyphs.glyph[nw_font3d_target(c)];
    struct numtl_s *mtl = g->icon[0] ? nw_font3d_icon(g->icon) : NULL;
    if (mtl) {
        nw_font3d_quad(mtl, x + dx * (NW_FONT3D_ICON_CELLS - 1.0f) * 0.5f, y, z, scalex, scaley);
    } else if (g->text[0]) {
        for (const char *s = g->text; *s; s++) {
            nw_font3d_letter(*s, x, y, z, dx, scalex, scaley, scalez);
            x += *s == ':' || *s == '.' ? dx * 0.5f : dx;
        }
    } else {
        nw_font3d_letter(g->model ? g->model : c, x, y, z, dx, scalex, scaley, scalez);
    }
}

void Text3D(char *txt, f32 x, f32 y, f32 z, f32 scalex, f32 scaley, f32 scalez, s32 align, s32 colour)
{
    s32 i;
    s32 l;
    f32 w;
    f32 f;
    f32 dx;
    f32 dy;
    f32 x0;
    f32 y0;
    f32 xpulse;
    struct font3dobj_s *obj;
    s32 idx;
    s32 accent;
    char c;
    char c1;

    SDL_LockSpinlock(&nw_font3d_lock);
    if (nw_font3d_handed) {
        nw_font3d_glyphs = nw_font3d_next;
    } else {
        nw_prompts_retail(&nw_font3d_glyphs);
    }
    SDL_UnlockSpinlock(&nw_font3d_lock);

    if (font3d_initialised == 0) {
        return;
    }
    if (font3d_scene == 0) {
        return;
    }
    font3d_dx = 0.0f;
    font3d_dy = 0.0f;
    font3d_xleft = font3d_xmid = font3d_xright = x;
    font3d_ytop = font3d_ymid = font3d_ybottom = y;
    if (txt == 0) {
        return;
    }
    l = strlen(txt);
    if (l < 1) {
        return;
    }

    for (i = 0, w = 0.0f; txt[i] != 0; i++) {
        if (txt[i] == '#') {
            if (txt[i + 1] != 0) {
                i++;
            }
        } else if (Game.language == 0x63) {
            if (txt[i + 1] != 0) {
                c1 = txt[i + 1];
                c = txt[i];
                f = 1.0f;
                if (c1 == ' ') {
                    if ((c == ':') || (c == '.')) {
                        f = 0.5f;
                    } else if (c == 'p') {
                        f = 12.0f;
                    }
                } else if (((c == '8' || c == '9') || (c >= 'A' && c <= 'F')) &&
                           ((c1 >= '0' && c1 <= '9') || (c1 >= 'A' && c1 <= 'F'))) {
                    f = FONT3D_JSCALEDX;
                    if (txt[i + 2] == 'B' &&
                        ((txt[i + 3] == 'D' && CombinationCharacterBD(c, c1)) ||
                         (txt[i + 3] == 'C' && CombinationCharacterBC(c, c1)))) {
                        i = i + 2;
                    }
                }
                w += f;
                i++;
            }
        } else {
            if (nw_font3d_target(txt[i]) >= 0) {
                w += nw_font3d_width(txt[i]);
            } else if ((txt[i] == ':') || (txt[i] == '.')) {
                w += 0.5f;
            } else if (txt[i] == 'p') {
                w += 12.0f;
            } else {
                w += 1.0f;
            }
        }
    }

    dx = scalex * 0.1f;
    font3d_dx = dx;
    dy = (scaley * 0.1f) * FONT3DYMUL;
    font3d_dy = dy;
    uint64_t text = (uint64_t)nw_font3d_text(__builtin_return_address(0), txt, x, y, dy * 0.5f) << 32;
    i = align & 5;
    if (i == 4) {
        y = y + dy * 0.5f;
    } else if (i == 1) {
        y = y - dy * 0.5f;
    }
    i = align & 0xA;
    if (i == 8) {
        x = x - (dx * w - dx * 0.5f);
    } else if (i == 2) {
        x = x + dx * 0.5f;
    } else {
        x = x - (dx * w * 0.5f - dx * 0.5f);
    }
    struct numtl_s **grey = colour == NW_FONT3D_GREY ? nw_font3d_grey_table() : NULL;
    struct numtl_s **theme = nw_menu_theme_table(nw_holiday_menu_theme(), colour);
    i = ((u32)colour < 5) ? colour : 0;
    nurndr_forced_mtl_table = theme ? theme : grey ? grey : &Font3DMtlTab[i][0];
    font3d_xleft = x - dx * 0.5f;

    for (i = 0; i < l; i++) {
        nw_interp_slot(&nw_font3d_texts, text | (uint32_t)i);
        c = txt[i];
        xpulse = 1.0f;
        if (Game.language == 0x63) {
            c1 = txt[i + 1];
            if (c1 == 0) {
                goto Finish;
            }
            if ((c != '#') && (c1 != ' ')) {
                goto Skip;
            }
        }
        if ((c >= 0) || (c == (char)0xF8) || (c == (char)0xFE)) {
            if (c == '#') {
                if (txt[i + 1] != 0) {
                    switch (txt[i + 1]) {
                        case 'o': idx = 0; break;
                        case 'w': idx = 1; break;
                        case 'c': idx = 2; break;
                        case 'b': idx = 3; break;
                        case 'g': idx = 4; break;
                        default: idx = -1; break;
                    }
                    if (idx != -1) {
                        nurndr_forced_mtl_table = &Font3DMtlTab[idx][0];
                    }
                    i++;
                }
                continue;
            } else if (nw_font3d_target(c) >= 0) {
                nw_font3d_glyph(c, x, y, z, dx, scalex, scaley, scalez);
            } else if (nw_font3d_subtitle_marks && c == '!' && nw_font3d_remap(c) < 0) {
                nw_font3d_exclamation(x, y, z, scalex, scaley, scalez, false);
            } else if ((c >= 'a' && c <= 'z') && (nw_font3d_remap(c) == -1)) {
                obj = &Font3DObjTab[c - 'a'];
                if (obj->i != -1) {
                    if ((obj->flags & 2) != 0) {
                        if (ObjTab[obj->i].obj.special != 0) {
                            DrawPanel3DObject(obj->i, x, y, z,
                                obj->scale * scalex, obj->scale * scaley,
                                obj->scale * scalez, 0, 0, 0,
                                ObjTab[obj->i].obj.scene, ObjTab[obj->i].obj.special, 1);
                        }
                    } else if ((obj->flags & 1) != 0) {
                        DrawPanel3DCharacter(obj->i, x, y, z,
                            obj->scale * scalex, obj->scale * scaley,
                            obj->scale * scalez, 0, 0, 0, obj->action,
                            obj->anim_time, 1);
                    }
                }
            } else {
                idx = nw_font3d_remap(c);
                if (idx != -1) {
                    if (c == 'x' || c == 't' || c == 'o' || c == 's') {
                        f = 1.0f;
                    } else {
                        f = 4.0f;
                    }
                    if ((c == ':') || (c == '.')) {
                        x0 = x - dx * 0.25f;
                    } else if (c == 'p') {
                        x0 = x + dx * 5.5f;
                    } else {
                        x0 = x;
                    }
                    if (c == (char)0xFE) {
                        x0 = x0 - dx * 0.2f;
                        y0 = y + dy * 0.3f;
                    } else {
                        y0 = y;
                    }
                    DrawPanel3DObject(-1, x0, y0, z, FONT3DSIZE * scalex,
                        FONT3DSIZE * scaley, (FONT3DSIZE * scalez) * f, 0, 0, 0,
                        font3d_scene, Font3DTab[idx].obj.special, 1);
                }
            }
        } else if (nw_font3d_subtitle_marks && (c == (char)0xa8 || c == (char)0xad)) {
            idx = nw_font3d_remap(c == (char)0xa8 ? '?' : '!');
            if (c == (char)0xad && idx < 0) {
                nw_font3d_exclamation(x, y, z, scalex, scaley, scalez, true);
            } else if (idx != -1) {
                DrawPanel3DObject(-1, x, y, z, FONT3DSIZE * scalex,
                    FONT3DSIZE * scaley, (FONT3DSIZE * scalez) * 4.0f, 0, 0, 0x8000,
                    font3d_scene, Font3DTab[idx].obj.special, 1);
            }
        } else if (c < 0) {
            accent = RemapAccentedCharacter(&c);
            if (accent != -1) {
                idx = nw_font3d_remap(c);
                if (idx != -1) {
                    DrawPanel3DObject(-1, x, y, z, FONT3DSIZE * scalex,
                        FONT3DSIZE * scaley, (FONT3DSIZE * scalez) * 4.0f, 0, 0, 0,
                        font3d_scene, Font3DTab[idx].obj.special, 1);
                }
                DrawPanel3DObject(-1, x, y, z, FONT3DSIZE * scalex,
                    FONT3DSIZE * scaley, (FONT3DSIZE * scalez) * 6.0f, 0, 0, 0,
                    font3d_scene, Font3DAccentTab[accent].obj.special, 1);
            }
        }
    Skip:
        if (nw_font3d_target(c) >= 0) {
            x = x + (dx * nw_font3d_width(c)) * xpulse;
        } else if ((c == ':') || (c == '.')) {
            x = x + (dx * 0.5f) * xpulse;
        } else if (c == 'p') {
            x = x + (dx * 12.0f) * xpulse;
        } else {
            x = x + dx * xpulse;
        }
        if (Game.language == 0x63) {
            i++;
        }
    }

Finish:
    nw_interp_slot(NULL, 0);
    font3d_xright = x - dx * 0.5f;
    font3d_xmid = (font3d_xleft + font3d_xright) * 0.5f;
    font3d_ytop = y + dy * 0.5f;
    font3d_ybottom = y - dy * 0.5f;
    font3d_ymid = (font3d_ytop + font3d_ybottom) * 0.5f;
    nurndr_forced_mtl_table = 0;
}
