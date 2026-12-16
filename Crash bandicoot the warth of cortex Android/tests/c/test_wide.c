#include <math.h>
#include <stdio.h>
#include <string.h>

#include "nu_port.h"
#include "game/gametypes.h"
#include "gamelib/gcutscn.h"
#include "nu3d/nuvport.h"
#include "numath/numtx.h"
#include "port/wide.h"

extern float WUMPAOBJSX, WUMPATXTSX, LIVESOBJSX, CRATEOBJSX, PANELCRUNCHX, FIREBOSSBARX;
extern float PANEL3DMULX;
extern int PS2_VCNTR_X, PS2_REZ_W;
extern int SWIDTH, MAXVPSIZEX, MAXVPSIZEY;
extern volatile int bgload_complete;
extern struct ldata_s *LDATA;
extern int Level;
extern float AIVISRANGE;

static int failures;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

static int near(float a, float b)
{
    return fabsf(a - b) < 1e-4f;
}

int main(void)
{
    CHECK(nw_wide.k == 1.0f && nw_wide.aspect == 0.75f && nw_wide.width == 640 && !nw_wide.pvs_all);
    CHECK(nw_wide.hud == 1.0f && nw_wide.draw == 1.0f && nw_wide.draw2 == 1.0f && nw_wide.distance == 1.0f);

    nw_wide_set(4.0f / 3.0f, 16.0f / 9.0f);
    CHECK(nw_wide.width == 640 && nw_wide.k == 1.0f && nw_wide.aspect == 0.75f && nw_wide.hud == 1.0f);
    CHECK(nw_wide.draw == 1.0f && nw_wide.draw2 == 1.0f && !nw_wide.pvs_all);
    nw_wide_set(16.0f / 9.0f, 16.0f / 9.0f);
    CHECK(nw_wide.width == 854 && near(nw_wide.k, 854.0f / 640.0f) && near(nw_wide.aspect, 0.75f * 640.0f / 854.0f));
    CHECK(near(nw_wide.hud, nw_wide.k) && fabsf(nw_wide.draw - 1.08f) < 0.01f && nw_wide.pvs_all);
    CHECK(near(nw_wide.draw2, nw_wide.draw * nw_wide.draw) && nw_wide.distance == 1.0f);
    nw_wide_set(21.0f / 9.0f, 16.0f / 9.0f);
    CHECK(nw_wide.width == 1120);
    nw_wide_set(3440.0f / 1440.0f, 16.0f / 9.0f);
    CHECK(nw_wide.width == 1146);
    nw_wide_set(32.0f / 9.0f, 16.0f / 9.0f);
    CHECK(nw_wide.width == 1706 && near(nw_wide.hud, 854.0f / 640.0f));
    CHECK(near(WUMPAOBJSX, -0.8f - 214.0f / 640.0f) && near(WUMPATXTSX - WUMPAOBJSX, 0.1f) &&
          near(LIVESOBJSX, 0.53f + 214.0f / 640.0f) && CRATEOBJSX == -0.29f);
    /* The boss head is drawn at depth 1.25, its bar at 1: on screen the head moves as far, less its inset */
    CHECK(near(FIREBOSSBARX, 0.65f + 214.0f / 640.0f) &&
          near(PANELCRUNCHX, 1.01f + 1.25f * (214.0f / 640.0f - 0.08f)));
    nw_wide_set(32.0f / 9.0f, 0.0f);
    CHECK(near(nw_wide.hud, nw_wide.k) && near(WUMPAOBJSX, -0.8f - 1066.0f / 640.0f));
    nw_wide_set(32.0f / 9.0f, 4.0f / 3.0f);
    CHECK(nw_wide.hud == 1.0f && near(WUMPAOBJSX, -0.8f));
    nw_wide_set(16.0f / 9.0f, 0.5f);
    CHECK(nw_wide.hud == 1.0f);
    nw_wide_set(5.0f, 16.0f / 9.0f);
    CHECK(nw_wide.width == 1706 && fabsf(nw_wide.draw - 1.52f) < 0.01f);
    nw_wide_set(1.25f, 16.0f / 9.0f);
    CHECK(nw_wide.width == 640 && nw_wide.k == 1.0f);
    nw_wide_set(0.0f, 16.0f / 9.0f);
    CHECK(nw_wide.width == 640 && nw_wide_width() == 640 && near(WUMPAOBJSX, -0.8f) && near(LIVESOBJSX, 0.53f));
    CHECK(near(PANELCRUNCHX, 1.01f) && near(FIREBOSSBARX, 0.65f));

    PANEL3DMULX = 640.0f / 1200.0f;
    struct numtx_s hud = { ._00 = 1.0f, ._02 = 0.5f, ._11 = 1.0f, ._22 = 1.0f, ._33 = 1.0f, ._30 = 0.4f, ._32 = 1.0f };
    nw_wide_hud(&hud);
    CHECK(hud._00 == 1.0f && hud._20 == 0.0f);
    hud._30 = 2.0f * PANEL3DMULX * 1.25f;
    hud._32 = 1.25f;
    nw_wide_hud(&hud);
    CHECK(near(hud._00, 1.0f + 0.5f * PANEL3DMULX) && near(hud._20, PANEL3DMULX) && hud._10 == 0.0f);
    hud._00 = 1.0f;
    hud._20 = 0.0f;
    hud._30 = -hud._30;
    nw_wide_hud(&hud);
    CHECK(near(hud._00, 1.0f - 0.5f * PANEL3DMULX) && near(hud._20, -PANEL3DMULX));

    struct nuviewport_s *vp = NuVpGetCurrentViewport();
    PS2_VCNTR_X = 0x800;
    PS2_REZ_W = SWIDTH = MAXVPSIZEX = 640;
    MAXVPSIZEY = 512;
    bgload_complete = 0;
    nw_wide_request(16.0f / 9.0f, 0.0f);
    nw_wide_poll();
    CHECK(nw_wide.width == 640 && PS2_REZ_W == 640);
    bgload_complete = 1;
    nw_wide_poll();
    CHECK(nw_wide.width == 854 && nw_wide_width() == 854 && PS2_REZ_W == 854 && SWIDTH == 854 && MAXVPSIZEX == 854);
    CHECK(vp->width == 854 << 4 && vp->height == 512 << 3 && vp->x == (0x800 - 427) << 4);
    CHECK(near(WUMPAOBJSX, -0.8f - 214.0f / 640.0f));
    nw_wide_request(4.0f / 3.0f, 0.0f);
    nw_wide_request(4.0f / 3.0f, 16.0f / 9.0f);
    nw_wide_poll();
    CHECK(nw_wide.width == 640 && PS2_REZ_W == 640 && vp->width == 640 << 4 && vp->x == (0x800 - 320) << 4);
    CHECK(near(WUMPAOBJSX, -0.8f) && near(LIVESOBJSX, 0.53f));
    nw_wide_set(16.0f / 9.0f, 16.0f / 9.0f);
    nw_wide_poll();
    CHECK(nw_wide.width == 854 && PS2_REZ_W == 640);
    nw_wide_set(4.0f / 3.0f, 16.0f / 9.0f);

    bgload_complete = 0;
    nw_wide_draw_distance(200);
    nw_wide_poll();
    CHECK(nw_wide.draw == 2.0f && nw_wide.draw2 == 4.0f && nw_wide.width == 640 && nw_wide.distance == 2.0f);
    nw_wide_set(16.0f / 9.0f, 16.0f / 9.0f);
    CHECK(fabsf(nw_wide.draw - 2.16f) < 0.02f && near(nw_wide.draw2, nw_wide.draw * nw_wide.draw));
    CHECK(nw_wide.distance == 2.0f);
    nw_wide_draw_distance(100);
    nw_wide_poll();
    CHECK(fabsf(nw_wide.draw - 1.08f) < 0.01f && nw_wide.distance == 1.0f);
    nw_wide_set(4.0f / 3.0f, 16.0f / 9.0f);
    CHECK(nw_wide.draw == 1.0f && nw_wide.draw2 == 1.0f && nw_wide.distance == 1.0f);


    struct ldata_s ldata = { .farclip = 91 };
    LDATA = &ldata;
    Level = 10;
    nw_wide_draw_distance(400);
    nw_wide_poll();
    CHECK(AIVISRANGE == 25.0f && nw_wide_ai_range2() == 625.0f);
    ldata.farclip = 20;
    CHECK(nw_wide_ai_range2() == 400.0f);
    ldata.farclip = 200;
    ldata.flags = 0x200;
    CHECK(nw_wide_ai_range2() == 40000.0f);
    ldata.flags = 0;
    Level = 0x25;
    CHECK(nw_wide_ai_range2() == 40000.0f);
    nw_wide_draw_distance(100);
    nw_wide_poll();

    struct instNUGCUTSCENE_s chamber = { 0 }, other = { 0 };
    memcpy(chamber.name, "tro\\inchambr.cut", sizeof(chamber.name));
    memcpy(other.name, "ro2\\corridor.cut", sizeof(other.name));
    char tiny_name[] = "CS_Tiny_group", dingo_name[] = "CS_Dingo_group", cortex_name[] = "CS_Cortex_group";
    struct NUGCUTCHAR_s tiny = { .name = tiny_name }, dingo = { .name = dingo_name }, cortex = { .name = cortex_name };
    nw_wide_set(4.0f / 3.0f, 16.0f / 9.0f);
    CHECK(nw_wide_cut_frame(&chamber, &tiny, 800.0f) == 800.0f);
    CHECK(nw_wide_cut_frame(&chamber, &tiny, 2000.0f) == 2000.0f);
    nw_wide_set(16.0f / 9.0f, 16.0f / 9.0f);
    CHECK(nw_wide_cut_frame(&chamber, &tiny, 783.5f) == 783.5f && nw_wide_cut_frame(&chamber, &tiny, 784.0f) == 783.0f);
    CHECK(nw_wide_cut_frame(&chamber, &tiny, 871.5f) == 783.0f && nw_wide_cut_frame(&chamber, &tiny, 872.0f) == 872.0f);
    CHECK(nw_wide_cut_frame(&chamber, &tiny, 1934.0f) == 1933.0f);
    CHECK(nw_wide_cut_frame(&chamber, &tiny, 2246.5f) == 1933.0f);
    CHECK(nw_wide_cut_frame(&chamber, &tiny, 2247.0f) == 2247.0f);
    CHECK(nw_wide_cut_frame(&chamber, &dingo, 1950.0f) == 1933.0f);
    CHECK(nw_wide_cut_frame(&chamber, &dingo, 1975.0f) == 1975.0f);
    CHECK(nw_wide_cut_frame(&chamber, &cortex, 1950.0f) == 1950.0f);
    CHECK(nw_wide_cut_frame(&other, &tiny, 800.0f) == 800.0f);
    nw_wide_set(4.0f / 3.0f, 16.0f / 9.0f);

    if (failures) {
        fprintf(stderr, "wide: %d checks failed\n", failures);
        return 1;
    }
    printf("wide: all checks passed\n");
    return 0;
}
