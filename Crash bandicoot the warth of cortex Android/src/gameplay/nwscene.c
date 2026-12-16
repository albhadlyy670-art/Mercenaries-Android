#include "gameplay/nwscene.h"

#include <SDL3/SDL.h>

#include "gfx/tex.h"
#include "numath/numathtypes.h"
#include "nu3d/nugobj.h"
#include "nu3d/numtl.h"
#include "nu3d/nutex.h"

#define NW_SCENE_VERTEX 36
#define NW_SCENE_MATERIALS 64
#define NW_SCENE_MESHES 256
#define NW_SCENE_OBJECTS 256

typedef struct NwSceneCursor {
    const uint8_t *p, *end;
} NwSceneCursor;

static const uint8_t *nw_scene_take(NwSceneCursor *c, size_t n, const char *what)
{
    if ((size_t)(c->end - c->p) < n) {
        SDL_SetError("%s cut short", what);
        return NULL;
    }
    const uint8_t *at = c->p;
    c->p += n;
    return at;
}

static uint32_t nw_scene_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static float nw_scene_rdf(const uint8_t *p)
{
    float f;
    SDL_memcpy(&f, p, sizeof(f));
    return f;
}

static bool nw_scene_count(NwSceneCursor *c, uint32_t max, const char *what, uint32_t *out)
{
    const uint8_t *p = nw_scene_take(c, 4, what);
    if (!p) {
        return false;
    }
    *out = nw_scene_rd32(p);
    return *out <= max || SDL_SetError("%u %s", *out, what);
}

static int16_t nw_scene_fixed(float f)
{
    return (int16_t)SDL_clamp(f * 4096.0f, -32767.0f, 32767.0f);
}

static bool nw_scene_part(NwScene *s, NwSceneMesh *m, NwScenePart *part, NwSceneCursor *c)
{
    const uint8_t *h = nw_scene_take(c, 12, "part");
    if (!h) {
        return false;
    }
    uint32_t nv = nw_scene_rd32(h + 4), nt = nw_scene_rd32(h + 8);
    part->material = nw_scene_rd32(h);
    if (part->material >= s->nmaterials || nv > 65536 || nt > 65536) {
        return SDL_SetError("part: material %u, %u vertices, %u triangles", part->material, nv, nt);
    }
    const uint8_t *p = nw_scene_take(c, (size_t)nv * NW_SCENE_VERTEX, "vertices");
    const uint8_t *t = p ? nw_scene_take(c, (size_t)nt * 12, "triangles") : NULL;
    if (!t) {
        return false;
    }
    NwVifVertex *verts = SDL_calloc(nv ? nv : 1, sizeof(*verts));
    uint32_t *tris = SDL_calloc(nt ? nt * 3 : 1, sizeof(*tris));
    part->mesh = (NwVifMesh){ .verts = verts, .tris = tris, .nverts = nv, .ntris = nt, .nbatches = 1, .vcap = nv,
                              .tcap = nt * 3 };
    if (!verts || !tris) {
        return false;
    }
    for (uint32_t i = 0; i < nv; i++, p += NW_SCENE_VERTEX) {
        NwVifVertex *vt = &verts[i];
        for (int a = 0; a < 4; a++) {
            vt->pos[a] = nw_scene_rdf(p + 4 * a);
        }
        for (int a = 0; a < 3; a++) {
            m->min[a] = SDL_min(m->min[a], vt->pos[a]);
            m->max[a] = SDL_max(m->max[a], vt->pos[a]);
        }
        vt->tex[0] = nw_scene_fixed(nw_scene_rdf(p + 24));
        vt->tex[1] = nw_scene_fixed(nw_scene_rdf(p + 28));
        vt->tex[2] = nw_scene_fixed(nw_scene_rdf(p + 16));
        vt->tex[3] = nw_scene_fixed(nw_scene_rdf(p + 20));
        for (int k = 0; k < 4; k++) {
            vt->col[k] = (uint8_t)((p[32 + k] * 0x80 + 127) / 255);
        }
    }
    for (uint32_t i = 0; i < nt * 3; i++) {
        tris[i] = nw_scene_rd32(t + 4 * i);
        if (tris[i] >= nv) {
            return SDL_SetError("part: index %u of %u", tris[i], nv);
        }
    }
    return true;
}

static bool nw_scene_parse(NwScene *s, NwSceneCursor *c)
{
    const uint8_t *magic = nw_scene_take(c, 4, "header");
    if (!magic || SDL_memcmp(magic, "NWS1", 4) != 0) {
        return SDL_SetError("not an NWS1 file");
    }
    if (!nw_scene_count(c, NW_SCENE_IMAGES, "images", &s->nimages) ||
        !(s->image = SDL_calloc(s->nimages + 1, sizeof(*s->image)))) {
        return false;
    }
    for (uint32_t k = 0; k < s->nimages; k++) {
        const uint8_t *h = nw_scene_take(c, 4, "image");
        uint32_t size = h ? nw_scene_rd32(h) : 0;
        const uint8_t *png = h ? nw_scene_take(c, size, "image") : NULL;
        if (!png || !nw_scene_take(c, (4 - size % 4) % 4, "image")) {
            return false;
        }
        s->image[k] = (NwSceneImage){ png, size };
    }
    if (!nw_scene_count(c, NW_SCENE_MATERIALS, "materials", &s->nmaterials) ||
        !(s->material = SDL_calloc(s->nmaterials + 1, sizeof(*s->material)))) {
        return false;
    }
    for (uint32_t k = 0; k < s->nmaterials; k++) {
        const uint8_t *p = nw_scene_take(c, NW_SCENE_MATERIAL_NAME + 4, "material");
        if (!p) {
            return false;
        }
        SDL_memcpy(s->material[k].name, p, NW_SCENE_MATERIAL_NAME);
        s->material[k].image = (int)nw_scene_rd32(p + NW_SCENE_MATERIAL_NAME);
        if (s->material[k].image < -1 || s->material[k].image >= (int)s->nimages) {
            return SDL_SetError("material %s: image %d", s->material[k].name, s->material[k].image);
        }
    }
    if (!nw_scene_count(c, NW_SCENE_MESHES, "meshes", &s->nmeshes) ||
        !(s->mesh = SDL_calloc(s->nmeshes + 1, sizeof(*s->mesh)))) {
        return false;
    }
    for (uint32_t k = 0; k < s->nmeshes; k++) {
        NwSceneMesh *m = &s->mesh[k];
        for (int a = 0; a < 3; a++) {
            m->min[a] = 1e9f;
            m->max[a] = -1e9f;
        }
        uint32_t nparts;
        if (!nw_scene_count(c, NW_SCENE_PARTS, "parts", &nparts) ||
            !(m->part = SDL_calloc(nparts + 1, sizeof(*m->part)))) {
            return false;
        }
        for (uint32_t i = 0; i < nparts; i++) {
            m->nparts = i + 1;
            if (!nw_scene_part(s, m, &m->part[i], c)) {
                return false;
            }
        }
    }
    if (!nw_scene_count(c, NW_SCENE_OBJECTS, "objects", &s->nobjects) ||
        !(s->object = SDL_calloc(s->nobjects + 1, sizeof(*s->object)))) {
        return false;
    }
    for (uint32_t k = 0; k < s->nobjects; k++) {
        NwSceneObject *o = &s->object[k];
        const uint8_t *p = nw_scene_take(c, NW_SCENE_OBJECT_NAME + 4 + 64, "object");
        if (!p) {
            return false;
        }
        SDL_memcpy(o->name, p, NW_SCENE_OBJECT_NAME);
        o->mesh = nw_scene_rd32(p + NW_SCENE_OBJECT_NAME);
        if (o->mesh >= s->nmeshes) {
            return SDL_SetError("object %s: mesh %u", o->name, o->mesh);
        }
        for (int i = 0; i < 16; i++) {
            o->mtx[i / 4][i % 4] = nw_scene_rdf(p + NW_SCENE_OBJECT_NAME + 4 + 4 * i);
        }
    }
    return c->p == c->end || SDL_SetError("%u bytes after the objects", (unsigned)(c->end - c->p));
}

bool nw_scene_read(NwScene *s, const uint8_t *data, size_t size)
{
    NwSceneCursor c = { data, data + size };
    SDL_zerop(s);
    if (!nw_scene_parse(s, &c)) {
        nw_scene_free(s);
        return false;
    }
    return true;
}

void nw_scene_free(NwScene *s)
{
    for (uint32_t k = 0; s->mesh && k < s->nmeshes; k++) {
        for (uint32_t i = 0; i < s->mesh[k].nparts; i++) {
            SDL_free(s->mesh[k].part[i].mesh.verts);
            SDL_free(s->mesh[k].part[i].mesh.tris);
        }
        SDL_free(s->mesh[k].part);
    }
    SDL_free(s->image);
    SDL_free(s->material);
    SDL_free(s->mesh);
    SDL_free(s->object);
    SDL_zerop(s);
}

int nw_scene_material(const NwScene *s, const char *name)
{
    for (uint32_t k = 0; k < s->nmaterials; k++) {
        if (SDL_strcmp(s->material[k].name, name) == 0) {
            return (int)k;
        }
    }
    return -1;
}

int nw_scene_texture(const NwScene *s, int image)
{
    if (image < 0 || image >= (int)s->nimages) {
        SDL_SetError("no image %d", image);
        return 0;
    }
    SDL_IOStream *io = SDL_IOFromConstMem(s->image[image].png, s->image[image].size);
    SDL_Surface *png = io ? SDL_LoadPNG_IO(io, true) : NULL;
    SDL_Surface *img = png ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_ABGR32) : NULL;
    SDL_DestroySurface(png);
    if (!img) {
        return 0;
    }
    int w = img->w, h = img->h, levels = 0;
    size_t size = 0;
    while (levels < NW_TEX_LEVELS && w >> levels >= 8 && h >> levels >= 8) {
        size += (size_t)(w >> levels) * (size_t)(h >> levels) * 4;
        levels++;
    }
    uint8_t *bits = (w & (w - 1)) || (h & (h - 1)) || !levels ? NULL : SDL_malloc(size);
    if (!bits) {
        SDL_DestroySurface(img);
        SDL_SetError("image %d: %dx%d, not a power of two of 8 or more", image, w, h);
        return 0;
    }
    for (int y = 0; y < h; y++) {
        SDL_memcpy(bits + (size_t)y * w * 4, (const uint8_t *)img->pixels + (size_t)y * img->pitch, (size_t)w * 4);
    }
    SDL_DestroySurface(img);
    /* 2x2 box mips */
    uint8_t *prev = bits;
    for (int l = 1; l < levels; l++) {
        int pw = w >> (l - 1), lw = w >> l, lh = h >> l;
        uint8_t *cur = prev + (size_t)pw * (h >> (l - 1)) * 4;
        for (int y = 0; y < lh; y++) {
            for (int x = 0; x < lw; x++) {
                for (int k = 0; k < 4; k++) {
                    const uint8_t *a = prev + ((size_t)(2 * y) * pw + 2 * x) * 4 + k;
                    cur[((size_t)y * lw + x) * 4 + k] = (uint8_t)((a[0] + a[4] + a[pw * 4] + a[pw * 4 + 4] + 2) / 4);
                }
            }
        }
        prev = cur;
    }
    struct nutex_s spec = { 3, w, h, levels, bits, NULL };
    int tid = NuTexCreate(&spec);
    SDL_free(bits);
    return tid;
}

NwGpuMesh *nw_scene_gpu_mesh(const NwVifMesh *src, int percent)
{
    NwGpuMesh *gm = src && src->verts ? SDL_calloc(1, sizeof(*gm)) : NULL;
    NwVifVertex *verts = gm ? SDL_calloc(src->nverts ? src->nverts : 1, sizeof(*verts)) : NULL;
    uint32_t *tris = verts ? SDL_calloc(src->ntris ? src->ntris * 3 : 1, sizeof(*tris)) : NULL;
    if (!tris) {
        SDL_free(gm);
        SDL_free(verts);
        return NULL;
    }
    SDL_memcpy(verts, src->verts, src->nverts * sizeof(*verts));
    SDL_memcpy(tris, src->tris, src->ntris * 3 * sizeof(*tris));
    for (uint32_t i = 0; i < src->nverts; i++) {
        for (int c = 0; c < 3; c++) {
            verts[i].col[c] = (uint8_t)SDL_min(255, verts[i].col[c] * percent / 100);
        }
    }
    gm->mesh = (NwVifMesh){ .verts = verts, .tris = tris, .nverts = src->nverts, .ntris = src->ntris,
                            .nbatches = 1, .vcap = src->nverts, .tcap = src->ntris * 3 };
    return gm;
}

void nw_scene_gpu_swap(NwGpuMesh **slot, NwGpuMesh *gm)
{
    if (*slot) {
        nw_gpu_queue(NW_GPU_FREE_MESH, *slot);
    }
    *slot = gm;
    if (gm) {
        nw_gpu_queue(NW_GPU_UPLOAD_MESH, gm);
    }
}

struct numtl_s *nw_scene_mtl(int tid)
{
    struct numtl_s *mtl = NuMtlCreate(1);
    if (!mtl) {
        return NULL;
    }
    mtl->diffuse.r = 1.0f;
    mtl->diffuse.g = 1.0f;
    mtl->diffuse.b = 1.0f;
    mtl->alpha = 1.0f;
    mtl->attrib.cull = 2;
    mtl->attrib.zmode = 0;
    mtl->attrib.alpha = 0;
    mtl->attrib.lighting = 2;
    mtl->attrib.colour = 1;
    mtl->tid = tid;
    NuMtlUpdate(mtl);
    return mtl;
}

struct nugobj_s *nw_scene_gobj(struct nugobj_s *g, struct nugeom_s *geoms, NwGpuMesh *const *meshes,
                               struct numtl_s *const *mtls, int count, const struct nuvec_s *min,
                               const struct nuvec_s *max)
{
    struct nugeom_s *last = NULL;
    SDL_zerop(g);
    for (int k = 0; k < count; k++) {
        struct nugeom_s *geom = &geoms[k];
        SDL_zerop(geom);
        if (!meshes[k] || !mtls[k]) {
            continue;
        }
        geom->mtl = mtls[k];
        geom->dmastream = meshes[k];
        g->tricount += (int)meshes[k]->mesh.ntris;
        if (last) {
            last->next = geom;
        } else {
            g->geom = geom;
        }
        last = geom;
    }
    g->type = 0;
    g->ngobjs = 1;
    g->min = *min;
    g->max = *max;
    return g;
}
