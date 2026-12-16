#ifndef NUWORLD_GAMEPLAY_NWSCENE_H
#define NUWORLD_GAMEPLAY_NWSCENE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx/packet.h"
#include "gfx/vif.h"

struct nugeom_s;
struct nugobj_s;
struct numtl_s;
struct nuvec_s;

#define NW_SCENE_MATERIAL_NAME 16
#define NW_SCENE_OBJECT_NAME 32
#define NW_SCENE_IMAGES 16
#define NW_SCENE_PARTS 16 /* per mesh */

typedef struct NwSceneImage {
    const uint8_t *png; /* into the source data */
    size_t size;
} NwSceneImage;

typedef struct NwSceneMaterial {
    char name[NW_SCENE_MATERIAL_NAME + 1];
    int image; /* -1: untextured */
} NwSceneMaterial;

typedef struct NwScenePart {
    uint32_t material;
    NwVifMesh mesh;
} NwScenePart;

typedef struct NwSceneMesh {
    uint32_t nparts;
    NwScenePart *part;
    float min[3], max[3]; /* object space */
} NwSceneMesh;

typedef struct NwSceneObject {
    char name[NW_SCENE_OBJECT_NAME + 1];
    uint32_t mesh;
    float mtx[4][4]; /* numtx rows */
} NwSceneObject;

/* NWS1, tools/scene_mesh.py */
typedef struct NwScene {
    uint32_t nimages, nmaterials, nmeshes, nobjects;
    NwSceneImage *image;
    NwSceneMaterial *material;
    NwSceneMesh *mesh;
    NwSceneObject *object;
} NwScene;

bool nw_scene_read(NwScene *s, const uint8_t *data, size_t size);
void nw_scene_free(NwScene *s);
/* -1: none */
int nw_scene_material(const NwScene *s, const char *name);
/* NuTexCreate type 3 with mips, 0: error */
int nw_scene_texture(const NwScene *s, int image);

/* colours * percent / 100; untextured full = 200 */
NwGpuMesh *nw_scene_gpu_mesh(const NwVifMesh *src, int percent);
/* old one freed once no frame draws it */
void nw_scene_gpu_swap(NwGpuMesh **slot, NwGpuMesh *gm);
/* unlit, tid 0: none */
struct numtl_s *nw_scene_mtl(int tid);
struct nugobj_s *nw_scene_gobj(struct nugobj_s *g, struct nugeom_s *geoms, NwGpuMesh *const *meshes,
                               struct numtl_s *const *mtls, int count, const struct nuvec_s *min,
                               const struct nuvec_s *max);

#endif
