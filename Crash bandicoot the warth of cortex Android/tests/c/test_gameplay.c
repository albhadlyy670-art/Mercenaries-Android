#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#include "game/creature.h"
#include "game/gametypes.h"
#include "game/vehicle.h"
#include "game/vehicle.h"
#include "gamelib/terrain.h"
#include "gameplay/air.h"
#include "gameplay/airindicator.h"
#include "gameplay/bosscut.h"
#include "gameplay/bosshealth.h"
#include "gameplay/bosspics.h"
#include "gameplay/cheats.h"
#include "gameplay/edges.h"
#include "gameplay/firefly.h"
#include "gameplay/fixes.h"
#include "gameplay/gameplay.h"
#include "gameplay/ground.h"
#include "gameplay/hazards.h"
#include "gameplay/holiday.h"
#include "gameplay/hubgem.h"
#include "gameplay/jetpack.h"
#include "gameplay/line2d.h"
#include "gameplay/mech.h"
#include "gameplay/monkeybars.h"
#include "gameplay/nwscene.h"
#include "gameplay/plane.h"
#include "gameplay/roomlook.h"
#include "gameplay/slidespin.h"
#include "gameplay/steadycam.h"
#include "gameplay/submarine.h"
#include "gameplay/timetrial.h"
#include "gameplay/tweak.h"
#include "gameplay/vehiclehints.h"
#include "gfx/portrait.h"
#include "nu3d/nugscn.h"
#include "nu_port.h"
#include "numath/numtx.h"
#include "numath/nutrig.h"
#include "numath/nuvec.h"
#include "nups2/ps2ctl.h"
#include "port/hz.h"
#include "port/level.h"
#include "port/presence.h"

extern const unsigned char nw_holiday_christmas_look_toml[];
extern const size_t nw_holiday_christmas_look_toml_size;
extern struct MoveInfo CrashMoveInfo;
extern struct MoveInfo CocoMoveInfo;
extern struct MoveInfo MechMoveInfo;
extern struct cammtx_s GameCam[];
extern struct nuvec_s plr_target_firepos;
extern f32 vtog_time;
extern f32 vtog_duration;
extern s32 fadeval;
extern struct MoveInfo SubmarineMoveInfo;
extern f32 D_005F28F8[];
extern struct nuvec_s v001;
extern s32 vtog_blend;
extern s32 plr_terrain_ok;
extern s32 plr_rebound;
extern s32 VEHICLECONTROL;
extern struct ldata_s *LDATA;
extern struct gtimer_s GameTimer;
extern struct game_s Game;
extern f32 GRAVITY;
extern f32 in_speed;
extern f32 in_f_friction;
extern f32 in_s_friction;
extern NwTerI *TerI;
extern TerrainSetType *CurTerr;
extern s32 clock_ok;
extern struct rail_s Rail[];
extern struct obj_s *pObj[64];
extern s32 GAMEOBJECTCOUNT;
extern s32 Level;
extern s32 vtog_blend;
extern RailPosition *best_cRPos;
extern f32 SMOKEYSPEED;
extern f32 SMOKEYBOOSTSPEED;
extern f32 OFFROADERSEEK;
extern f32 OFFROADERSPEEDTIME;
extern struct MoveInfo OffRoaderMoveInfo;
extern struct ldata_s LData[44];
extern struct cursor_s Cursor;
extern char *LevelName[44][6], *HubName[6][6], *tWARPROOM[6];
extern s32 Hub;
extern s32 TimeTrial;
extern struct wumpa_s Wumpa[320];
extern struct gdeb_s GDeb[];
s32 HitWumpa(struct obj_s *obj, s32 destroy);
s32 WumpaCollisions(struct obj_s *obj);
void MoveLoopXZ(struct obj_s *obj, u16 *hdg);
u16 SeekRot(u16 a, u16 b, s32 shift);
u16 SeekRot__retail(u16 a, u16 b, s32 shift);

static int failures;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

static void close_creature_models(void)
{
    CRemap[0] = 0;
    CRemap[0xA7] = 1;
    CloseCreatures();
    CHECK(CRemap[0] == -1);
    CHECK(CRemap[0xA7] == -1);
}

static bool dangle(float speed)
{
    return CrashMoveInfo.DANGLESPEED == speed && CocoMoveInfo.DANGLESPEED == speed;
}

static void monkey_bars(int hz, float retail)
{
    nw_hz_set(hz);
    CrashMoveInfo.DANGLESPEED = CocoMoveInfo.DANGLESPEED = retail;
    nw_profile_apply(&(NwProfile){ 0 });
    CHECK(dangle(retail));
    nw_profile_apply(&(NwProfile){ .movement = NW_MOVEMENT_NHANCED });
    CHECK(dangle(retail * 3.35f));
    nw_profile_request(&(NwProfile){ .movement = { .monkey_bar_speed = 150 } });
    CHECK(dangle(retail * 3.35f));
    nw_gameplay_swap();
    CHECK(dangle(retail * 1.5f));
    CocoMoveInfo.DANGLESPEED = 1.0f;
    nw_profile_request(&(NwProfile){ .movement = { .monkey_bar_speed = 200 } });
    nw_gameplay_swap();
    CHECK(CrashMoveInfo.DANGLESPEED == retail * 2.0f && CocoMoveInfo.DANGLESPEED == 1.0f);
    CocoMoveInfo.DANGLESPEED = retail * 2.0f;
    nw_profile_request(&(NwProfile){ .movement = NW_MOVEMENT_RETAIL });
    nw_gameplay_swap();
    CHECK(dangle(retail));
}

static struct creature_s plr;
static struct CharacterModel model;
static struct animlist walk = { .speed = 1.0f };

/* Crash moved by retail's bar speed times moved. */
static float hang_walk(int action, float moved)
{
    plr.obj.anim.newaction = action;
    plr.obj.xz_distance = 0.015599999f * moved;
    nw_monkey_bars_animate(&plr);
    return walk.speed;
}

static void monkey_bar_anim(void)
{
    nw_hz_set(50);
    model.animlist[0x4D] = &walk;
    plr.obj.model = &model;
    plr.obj.dangle = 1;
    CHECK(hang_walk(0x4D, 2.0f) == 1.0f);
    nw_profile_apply(&(NwProfile){ .movement = NW_MOVEMENT_NHANCED });
    float twice = hang_walk(0x4D, 2.0f);
    CHECK(twice > 1.0f && twice < 2.0f && hang_walk(0x4D, 3.0f) > twice);
    CHECK(hang_walk(0x4D, 0.5f) == 1.0f);
    CHECK(hang_walk(0x4D, 10.0f) == hang_walk(0x4D, 20.0f));
    CHECK(hang_walk(0x20, 2.0f) == twice && plr.obj.anim.newaction == 0x4D);
    CHECK(hang_walk(0x20, 0.5f) == 1.0f && plr.obj.anim.newaction == 0x20);
    plr.obj.dangle = 2;
    CHECK(hang_walk(0x36, 2.0f) == 1.0f && plr.obj.anim.newaction == 0x36);
    plr.obj.dangle = 1;
    walk.speed = 9.0f;
    CHECK(hang_walk(0x4D, 2.0f) == 9.0f);
    walk.speed = 1.0f;
    CHECK(hang_walk(0x4D, 2.0f) == twice);
    nw_profile_apply(&(NwProfile){ 0 });
    CHECK(hang_walk(0x4D, 2.0f) == 1.0f);
}

static struct creature_s jumper;
static struct ldata_s level_data;

static bool ring_at(float feet, float *y, float *alpha)
{
    jumper.obj.pos.y = feet;
    return nw_air_indicator_at(&jumper, y, alpha);
}

static void air_indicator(void)
{
    float y = 0.0f, alpha = 0.0f;
    LDATA = &level_data;
    plr_terrain_ok = 1;
    jumper.obj.SCALE = 1.0f;
    jumper.obj.vehicle = -1;
    jumper.obj.layer_type = -1;
    jumper.obj.shadow = 2.0f;
    CHECK(ring_at(4.0f, &y, &alpha) && y == 2.0f && alpha == 1.0f);
    CHECK(ring_at(2.3f, &y, &alpha) && alpha > 0.0f && alpha < 1.0f);
    CHECK(!ring_at(2.05f, &y, &alpha));
    jumper.obj.ground = 2;
    CHECK(!ring_at(4.0f, &y, &alpha));
    jumper.obj.ground = 0;
    jumper.obj.dangle = 1;
    CHECK(!ring_at(4.0f, &y, &alpha));
    jumper.obj.dangle = 0;
    /* No floor: retail's miss, then GetSurfaceInfo's SAFEY; a crate or platform under him is one. */
    jumper.obj.shadow = 2000000.0f;
    CHECK(!ring_at(4.0f, &y, &alpha));
    jumper.obj.shadow = 2.0f;
    plr_terrain_ok = 0;
    CHECK(!ring_at(4.0f, &y, &alpha));
    jumper.obj.got_shadow = 1;
    CHECK(ring_at(4.0f, &y, &alpha) && y == 2.0f);
    jumper.obj.got_shadow = 0;
    plr_terrain_ok = 1;
    jumper.obj.layer_type = 1;
    jumper.obj.layer_shadow = 3.0f;
    CHECK(ring_at(4.0f, &y, &alpha) && y == 3.0f);
    jumper.obj.layer_type = -1;
    VEHICLECONTROL = 1;
    jumper.obj.vehicle = 0x20;
    CHECK(!ring_at(4.0f, &y, &alpha));
    VEHICLECONTROL = 0;
    jumper.obj.vehicle = -1;

    nw_profile_apply(&(NwProfile){ 0 });
    CHECK(!nw_profile.air_indicator);
    nw_air_indicator_draw(&jumper);
    nw_profile_apply(&(NwProfile){ .title_menu = true, .air_indicator = true });
    CHECK(nw_profile.air_indicator);
    nw_profile_request(&(NwProfile){ .air_indicator = false });
    CHECK(nw_profile.air_indicator);
    nw_gameplay_swap();
    CHECK(!nw_profile.air_indicator && nw_profile.title_menu);
    nw_profile_apply(&(NwProfile){ 0 });
}

static void boss_health(void)
{
    /* Rumble's and Fire's 3, Crunch Time's 4; Air Crunch's 100 has no phases. */
    CHECK(nw_boss_health_lines(1) == 0);
    CHECK(nw_boss_health_lines(3) == 2);
    CHECK(nw_boss_health_lines(4) == 3);
    CHECK(nw_boss_health_lines(100) == 0);
    char text[8];
    nw_boss_health_percent(100, text);
    CHECK(strcmp(text, "100%") == 0);
    nw_boss_health_percent(73, text);
    CHECK(strcmp(text, " 73%") == 0);
    nw_boss_health_percent(5, text);
    CHECK(strcmp(text, "  5%") == 0);
    nw_boss_health_percent(-3, text);
    CHECK(strcmp(text, "  0%") == 0);
    /* Crunch Time: 4 - its attack phase, which is 4 - Cortex's hits. */
    CHECK(nw_boss_health_crunch_time_hp(0) == 4);
    CHECK(nw_boss_health_crunch_time_hp(3) == 1);
    CHECK(nw_boss_health_crunch_time_hp(4) == 0);
    CHECK(nw_boss_health_crunch_time_hp(9) == 0);
    CHECK(nw_boss_health_crunch_time_hp((unsigned)-1) == 4);

    nw_profile_apply(&(NwProfile){ 0 });
    nw_boss_health_bar(0.65f, -0.85f, 1.0f, -0.1f, 0.1f, 2, 3);
    nw_profile_apply(&(NwProfile){ .boss_health = true });
    nw_boss_health_bar(0.65f, -0.85f, 1.0f, -0.1f, 0.1f, 2, 3);
    nw_profile_request(&(NwProfile){ .boss_health = false });
    CHECK(nw_profile.boss_health);
    nw_gameplay_swap();
    CHECK(!nw_profile.boss_health);
}

static void holiday(void)
{
    CHECK(nw_holiday_pick(11, 30) == NW_SEASON_NONE);
    CHECK(nw_holiday_pick(12, 1) == NW_SEASON_CHRISTMAS);
    CHECK(nw_holiday_pick(12, 31) == NW_SEASON_CHRISTMAS);
    CHECK(nw_holiday_pick(1, 1) == NW_SEASON_NONE);
    CHECK(nw_holiday_data(NW_SEASON_NONE) == NULL);
    const NwSeasonData *d = nw_holiday_data(NW_SEASON_CHRISTMAS);
    CHECK(d && d->from == 1201 && d->to == 1231 && SDL_strcmp(d->level, "hub") == 0);
    CHECK(d && nw_level_index(d->level) == 0x25 && nw_level_index("37") == 0x25 && nw_level_index("nowhere") < 0);
    CHECK(d && d->snow.layers == 10 && d->snow.flakes == 512 && d->snow.range == 15.0f && d->snow.size == 512.0f);
    CHECK(d && d->menu.ncolours == 3 && d->menu.colour[0][0] == 0xE0 && d->menu.colour[1][1] == 0xC0);
    CHECK(d && d->props.nblink == 4 && d->props.blink_ms > 0 && d->props.lit <= d->props.nblink);
    NwScene scene;
    CHECK(d && d->props.scene && nw_scene_read(&scene, d->props.scene, d->props.size));
    CHECK(scene.nobjects >= 22 && scene.nimages == 1);
    int garland = nw_scene_material(&scene, "garland");
    CHECK(garland >= 0 && scene.material[garland].image == 0 && nw_scene_material(&scene, "plain") >= 0);
    for (int b = 0; d && b < d->props.nblink; b++) {
        CHECK(nw_scene_material(&scene, d->props.blink[b]) >= 0);
    }
    size_t tris = 0;
    for (uint32_t o = 0; o < scene.nobjects; o++) {
        const NwSceneObject *obj = &scene.object[o];
        CHECK(obj->name[0] && obj->mtx[3][3] == 1.0f && obj->mtx[3][1] > 7.0f && obj->mtx[3][1] < 12.0f);
        for (uint32_t i = 0; i < scene.mesh[obj->mesh].nparts; i++) {
            tris += scene.mesh[obj->mesh].part[i].mesh.ntris;
        }
    }
    CHECK(tris > 1000);
    const uint8_t *png = scene.image[0].png;
    CHECK(scene.image[0].size > 8 && SDL_memcmp(png, "\x89PNG", 4) == 0);
    nw_scene_free(&scene);
    static const char cut[] = "NWS1\x00\x00\x00\x00\x01\x00\x00\x00garland";
    CHECK(!nw_scene_read(&scene, (const uint8_t *)cut, sizeof(cut) - 1) && scene.nmaterials == 0);

    static const char wrap[] = "from = \"12-24\"\nto = \"01-06\"\nlevel = \"hub\"\n[snow]\nlayers = 0\nflakes = 1\n"
                               "range_milli = 1000\nsize_milli = 1000\ndensity_milli = 0\nfall_milli = 0\n"
                               "sway_milli = 0\ncolour = 0\n[menu]\nselect = []\n[props]\nblink = []\nblink_ms = 100\n"
                               "lit = 0\ndim_percent = 0\n";
    NwSeasonData t;
    CHECK(nw_holiday_parse(&t, wrap, sizeof(wrap) - 1) && t.from == 1224 && t.to == 106 && !t.menu.ncolours &&
          !t.props.nblink && !t.props.scene);
    static const char bad[] = "from = \"13-01\"\nto = \"01-06\"\n";
    CHECK(!nw_holiday_parse(&t, bad, sizeof(bad) - 1));
    static const char lit[] = "from = \"12-24\"\nto = \"01-06\"\nlevel = \"hub\"\n[snow]\nlayers = 0\nflakes = 1\n"
                              "range_milli = 1000\nsize_milli = 1000\ndensity_milli = 0\nfall_milli = 0\n"
                              "sway_milli = 0\ncolour = 0\n[menu]\nselect = []\n[props]\nblink = [\"a\"]\n"
                              "blink_ms = 100\nlit = 2\ndim_percent = 0\n";
    CHECK(!nw_holiday_parse(&t, lit, sizeof(lit) - 1));

    NwRoomLook look;
    nw_room_look_default(&look);
    CHECK(nw_room_look_parse(&look, (const char *)nw_holiday_christmas_look_toml, nw_holiday_christmas_look_toml_size));
    CHECK(!look.grey_vertices && look.dark_keep > 0 && look.dark_keep < 100 && !look.pedestals && !look.logo);
    size_t size = 0;
    char *text = nw_room_look_text(&look, &size);
    NwRoomLook back;
    nw_room_look_default(&back);
    CHECK(text && nw_room_look_parse(&back, text, size) && back.dark_keep == look.dark_keep);
    SDL_free(text);

    CHECK(!nw_holiday_force("easter"));
    CHECK(nw_holiday_force("christmas") && nw_holiday_forced() == NW_SEASON_CHRISTMAS);
    s32 level = Level;
    nw_holiday_level();
    Level = 0x25;
    nw_profile_apply(&(NwProfile){ .holiday = true });
    CHECK(nw_holiday_season() == NW_SEASON_CHRISTMAS && nw_holiday_menu_season() == NW_SEASON_CHRISTMAS);
    CHECK(nw_holiday_snowfall() == &d->snow && nw_holiday_props() == &d->props && nw_holiday_menu_theme() == &d->menu);
    Level = 7;
    CHECK(nw_holiday_season() == NW_SEASON_NONE && nw_holiday_menu_season() == NW_SEASON_CHRISTMAS);
    CHECK(!nw_holiday_snowfall() && !nw_holiday_props() && nw_holiday_menu_theme() == &d->menu);
    Level = 0x25;
    nw_profile_apply(&(NwProfile){ 0 });
    CHECK(nw_holiday_season() == NW_SEASON_NONE && nw_holiday_menu_season() == NW_SEASON_NONE);
    CHECK(!nw_holiday_snowfall() && !nw_holiday_props() && !nw_holiday_menu_theme());
    nw_menu_theme_scope(true);
    CHECK(nw_menu_theme_table(NULL, 0) == NULL);
    nw_menu_theme_scope(false);
    CHECK(nw_holiday_force("off") && nw_holiday_forced() == NW_SEASON_NONE);
    nw_holiday_level();
    nw_profile_apply(&(NwProfile){ .holiday = true });
    CHECK(nw_holiday_season() == NW_SEASON_NONE);
    CHECK(nw_holiday_force("auto") && nw_holiday_forced() == -1);
    nw_profile_apply(&(NwProfile){ 0 });
    Level = level;
}

static void boss_pics(void)
{
    /* HUB.GSC's pads pcylinder57, 56, 55, 54, 53 */
    CHECK(nw_boss_pics_room(9.53f, 5.50f) == 0);
    CHECK(nw_boss_pics_room(9.54f, -5.50f) == 1);
    CHECK(nw_boss_pics_room(0.00f, -11.01f) == 2);
    CHECK(nw_boss_pics_room(-9.53f, -5.50f) == 3);
    CHECK(nw_boss_pics_room(-9.53f, 5.50f) == 4);
    CHECK(nw_boss_pics_room(0.0f, 10.0f) == -1);
    CHECK(nw_boss_pics_room(0.0f, 0.0f) == -1);

    NwPortraitVert v[4] = {
        { { -1.0f, -1.0f, 0.0f }, { 0.0f, 0.0f } },
        { { 1.0f, -1.0f, 0.0f }, { 0.0f, 0.0f } },
        { { -1.0f, 1.0f, 0.0f }, { 0.0f, 0.0f } },
        { { 1.0f, 1.0f, 0.0f }, { 0.0f, 0.0f } },
    };
    uint32_t tri[2][4] = { { 0, 1, 2, 0 }, { 1, 3, 2, 0 } };
    NwPortraitSurface surf = { { 1.0f, 0.0f, 0.0f }, NULL, 0, 0, false };
    NwPortraitMesh mesh = { v, tri, &surf, 4, 2, 1 };
    NwPortraitLook look = { 0.0f, 0.0f, 0.5f, { 0.0f, 0.0f, 0.0f }, { 0, 0, 0xFF }, 1 };
    uint8_t *px = nw_portrait_render(&mesh, &look, 32, 2);
    CHECK(px != NULL);
    if (px) {
        const uint8_t *mid = &px[(16 * 32 + 16) * 4], *corner = &px[0];
        CHECK(mid[0] == 0xFF && mid[3] > 0xC0 && mid[1] < 0x10);
        CHECK(corner[0] == 0);
        /* b is texel byte 1 */
        const uint8_t *rim = &px[(16 * 32 + 24) * 4];
        CHECK(rim[0] > 0x80 && rim[1] > 0x80 && rim[3] < 0x40);
        SDL_free(px);
    }
}

static void vehicle_hints(void)
{
    char lines[NW_VEHICLE_HINT_LINES][NW_VEHICLE_HINT_TEXT];
    Game.language = 0;
    CHECK(nw_vehicle_hints_lines(0x6B, lines) == 2);
    CHECK(strcmp(lines[0], "HOLD TO ACCELERATE o") == 0 && strcmp(lines[1], "JUMP x") == 0);
    CHECK(nw_vehicle_hints_lines(0x3B, lines) == 3 && strcmp(lines[2], "SPIN s") == 0);
    CHECK(nw_vehicle_hints_lines(0x36, lines) == 2 && strcmp(lines[1], "BARREL ROLL u v") == 0);
    CHECK(nw_vehicle_hints_lines(NW_VEHICLE_HINT_SWIM, lines) == 2 && strcmp(lines[0], "SWIM FASTER x") == 0);
    CHECK(nw_vehicle_hints_lines(0xB2, lines) == 3 && strcmp(lines[0], "HOLD TO SPRAY WATER s") == 0);
    CHECK(strcmp(lines[1], "YOU GO SLOWER WHILE SPRAYING") == 0 && strcmp(lines[2], "JUMP x") == 0);
    CHECK(nw_vehicle_hints_lines(0x53, lines) == 0);
    CHECK(nw_vehicle_hints_lines(0xA1, lines) == 0);
    CHECK(nw_vehicle_hints_lines(-1, lines) == 0);
    s32 level = Level;
    Level = 0x24;
    CHECK(nw_vehicle_hints_lines(0x36, lines) == 0);
    Level = level;
    Game.language = 2;
    CHECK(nw_vehicle_hints_lines(0x3B, lines) == 3 && strcmp(lines[1], "HALTEN: ZUR\232CK o") == 0);
    Game.language = 'c';
    CHECK(nw_vehicle_hints_lines(0x6B, lines) == 0);
    Game.language = 0;

    nw_profile_apply(&(NwProfile){ 0 });
    nw_vehicle_hints_reset();
    nw_vehicle_hints_draw();
    nw_profile_apply(&(NwProfile){ .vehicle_hints = true });
    nw_vehicle_hints_draw();
    nw_profile_request(&(NwProfile){ .vehicle_hints = false });
    nw_gameplay_swap();
    CHECK(!nw_profile.vehicle_hints);
}

static void steadycam(void)
{
    NwSteadyCam s = { 0 };
    CHECK(nw_steadycam_follow(&s, 0, 1, 0, true, 100) == 1.0f);
    /* A jump: 100 holds the take-off height, 50 half of it, 0 the PS2's. */
    CHECK(nw_steadycam_follow(&s, 0.1f, 2, 0, false, 100) == 1.0f);
    CHECK(nw_steadycam_follow(&s, 0.2f, 2, 0, false, 50) == 1.5f);
    CHECK(nw_steadycam_follow(&s, 0.3f, 2, 0, false, 0) == 2.0f);
    CHECK(nw_steadycam_follow(&s, 0.4f, 0.5f, 0, false, 100) == 0.5f);
    CHECK(nw_steadycam_follow(&s, 0.5f, 1.5f, 0, false, 100) == 0.5f);
    CHECK(nw_steadycam_follow(&s, 0.6f, 1.5f, 0, true, 100) == 1.5f);
    CHECK(nw_steadycam_follow(&s, 0.6f, 3.0f, 0, false, 100) == 1.5f);
    CHECK(nw_steadycam_follow(&s, 0.6f, 4.0f, 0, false, 100) == 1.5f);
    CHECK(nw_steadycam_follow(&s, 0.6f, 5.0f, 0, false, 100) == 2.0f);
    CHECK(nw_steadycam_follow(&s, 9.0f, 5.0f, 0, false, 100) == 5.0f);

    nw_profile_request(&(NwProfile){ .camera_stability = 70 });
    nw_gameplay_swap();
    CHECK(nw_profile.camera_stability == 70);
    nw_profile_apply(&(NwProfile){ 0 });
}

static bool near(float a, float b, float within)
{
    return fabsf(a - b) <= within * fabsf(b);
}

static NwProfile only(size_t offset)
{
    NwProfile p = { .movement = NW_MOVEMENT_RETAIL };
    *(bool *)((char *)&p.movement + offset) = true;
    return p;
}

static NwProfile neutral_arc(NwProfile p)
{
    p.movement.crash.jump_float = p.movement.crash.jump_weight = p.movement.crash.jump_height = 100;
    return p;
}

#define ONLY(f) only(offsetof(NwMovement, crash.f))
#define COCO_ONLY(f) only(offsetof(NwMovement, coco.f))
#define MECH_ONLY(f) only(offsetof(NwMovement, mech.f))
#define SUB_ONLY(f) only(offsetof(NwMovement, submarine.f))
#define JEEP_ONLY(f) only(offsetof(NwMovement, jeep.f))
#define ATLAS_ONLY(f) only(offsetof(NwMovement, atlasphere.f))
#define FIREFLY_ONLY(f) only(offsetof(NwMovement, firefly.f))
#define PLANE_ONLY(f) only(offsetof(NwMovement, plane.f))
#define SPACE_ONLY(f) only(offsetof(NwMovement, spacefighter.f))
#define TT_ONLY(f) only(offsetof(NwMovement, time_trial.f))
#define JET_ONLY(f) only(offsetof(NwMovement, jetpack.f))

static void crash_at(int hz, const NwProfile *p)
{
    nw_hz_set(hz);
    nw_profile_apply(&(NwProfile){ 0 });
    CrashMoveInfo.JUMPFRAMES0 = NW_HZ(5, 6);
    CrashMoveInfo.JUMPFRAMES1 = NW_HZ(10, 12);
    CrashMoveInfo.JUMPFRAMES2 = NW_HZ(15, 18);
    CrashMoveInfo.STARJUMPFRAMES = NW_HZ(20, 24);
    CrashMoveInfo.SPINFRAMES = NW_HZ(16, 20);
    CrashMoveInfo.SPINRESETFRAMES = NW_HZ(12, 15);
    CrashMoveInfo.RUNSPEED = NW_HZ(0.072f, 0.060000002f);
    CrashMoveInfo.SPRINTSPEED = NW_HZ(0.096f, 0.080000006f);
    CrashMoveInfo.SLIDESPEED = NW_HZ(0.096f, 0.080000006f);
    CocoMoveInfo.JUMPFRAMES0 = NW_HZ(5, 6);
    CocoMoveInfo.JUMPFRAMES1 = NW_HZ(10, 12);
    CocoMoveInfo.JUMPFRAMES2 = NW_HZ(15, 18);
    CocoMoveInfo.RUNSPEED = NW_HZ(0.06f, 0.050000004f);
    CocoMoveInfo.SPRINTSPEED = NW_HZ(0.089999996f, 0.075f);
    GRAVITY = NW_HZ(-0.0072000003f, -0.005f);
    VEHICLECONTROL = 0;
    nw_profile_apply(p);
    memset(&Character[0], 0, sizeof(Character[0]));
    Character[0].obj.vehicle = -1;
}

static void coco_at(int hz, const NwProfile *p)
{
    crash_at(hz, p);
    Character[0].obj.character = 1;
}

/* pull: the largest change of vertical speed in a frame after take-off, units a second squared. */
typedef struct Arc {
    float time, apex, reach, early, pull;
} Arc;

static struct nupad_s pad;
static short jump_character;
static signed char jump_type = 1;
static u8 jump_boing;

static struct MoveInfo *jump_info(void)
{
    return jump_character ? &CocoMoveInfo : &CrashMoveInfo;
}

static void retail_jump(struct creature_s *c, bool held)
{
    float speed = jump_info()->JUMPHEIGHT / jump_info()->JUMPFRAMES2;
    if (c->jump && c->jump_frame < c->jump_frames) {
        c->obj.mom.y = c->jump_type == 3 ? speed * 1.5f : speed;
    }
    if (!(c->obj.ground & 1)) {
        c->obj.mom.y += GRAVITY;
    }
    if (c->jump && c->jump_frame < c->jump_frames) {
        c->jump_frame++;
    }
    if (held || c->obj.boing) {
        if (c->jump == 1 && c->jump_type != 0 && c->jump_frames < jump_info()->JUMPFRAMES2) {
            c->jump_frames++;
        } else if (c->jump == 1) {
            c->jump = 2;
        }
    } else if (c->jump == 1 || c->jump == 2) {
        c->jump = 3;
    }
}

static Arc jump(int hz, const NwProfile *p, int hold)
{
    crash_at(hz, p);
    struct creature_s *c = &Character[0];
    c->obj.character = jump_character;
    float run = jump_info()->RUNSPEED, friction = NW_HZ(0.0072f, 0.005f), dt = 1.0f / hz;
    c->obj.mom.z = run;
    GameTimer.frame++;
    if (jump_boing) {
        pad.paddata = hold > 0 ? 0x40 : 0;
        pad.paddata_db = 0;
        c->obj.ground = 2;
        c->obj.boing = jump_boing;
        c->jump = 1;
        c->jump_type = jump_boing & 2 ? 3 : 1;
        c->jump_frames = jump_info()->JUMPFRAMES1 + 1;
        c->jump_frame = 0;
        nw_air_before(c, &pad);
        retail_jump(c, hold > 0);
        nw_air_move(c, &pad);
        c->obj.boing = 0;
    } else {
        pad.paddata = pad.paddata_db = 0x40;
        c->obj.ground = 1;
        nw_air_before(c, &pad);
        c->jump = 1;
        c->jump_type = jump_type;
        c->jump_frames = jump_type == 0 ? jump_info()->STARJUMPFRAMES : jump_info()->JUMPFRAMES0;
        c->jump_frame = 0;
        c->obj.ground = 0;
        nw_air_move(c, &pad);
    }
    Arc arc = { 0 };
    float was = c->obj.mom.y;
    for (int tick = 1; tick < 500; tick++) {
        GameTimer.frame++;
        pad.paddata = tick <= hold ? 0x40 : 0;
        pad.paddata_db = 0;
        in_speed = run;
        in_f_friction = in_s_friction = friction;
        MoveLoopXZ(&c->obj, &c->obj.thdg);
        c->obj.pos.y += c->obj.mom.y;
        c->obj.pos.z += c->obj.mom.z;
        arc.apex = fmaxf(arc.apex, c->obj.pos.y);
        if (tick == hz / 10) {
            arc.early = c->obj.pos.y;
        }
        c->obj.ground = c->obj.pos.y < 0.0f;
        if (c->obj.ground) {
            c->obj.pos.y = c->obj.mom.y = 0.0f;
            c->jump = 0;
        }
        nw_air_before(c, &pad);
        retail_jump(c, tick <= hold);
        nw_air_move(c, &pad);
        if (c->obj.ground) {
            arc.time = tick / (float)hz;
            arc.reach = c->obj.pos.z;
            break;
        }
        if (tick > 1) {
            arc.pull = fmaxf(arc.pull, fabsf(c->obj.mom.y - was) / (dt * dt));
        }
        was = c->obj.mom.y;
    }
    return arc;
}

static void jump_fall(void)
{
    NwProfile retail = { 0 }, on = neutral_arc(ONLY(jump_fall));
    for (int hold = 1; hold <= 100; hold += 99) {
        Arc pal = jump(50, &retail, hold), arc = jump(50, &on, hold);
        CHECK(near(arc.apex, pal.apex, 0.05f) && near(arc.reach, pal.reach, 0.05f));
        CHECK(fabsf(arc.time - pal.time) <= 0.05f);
        CHECK(arc.early > pal.early && arc.pull <= 61.0f);
    }
    for (int hold = 5; hold <= 100; hold += 95) {
        Arc arc = jump(50, &on, hold), ntsc = jump(60, &on, hold * 6 / 5);
        CHECK(near(ntsc.apex, arc.apex, 0.03f) && near(ntsc.reach, arc.reach, 0.05f));
        CHECK(fabsf(ntsc.time - arc.time) <= 0.03f);
    }
    CHECK(jump(50, &on, 5).apex > jump(50, &on, 1).apex && jump(50, &on, 100).apex > jump(50, &on, 5).apex);
    CHECK(near(jump(60, &retail, 120).apex, jump(50, &retail, 100).apex, 0.03f));

    Arc pal = jump(50, &retail, 100);
    for (int i = 0; i < 8; i++) {
        NwProfile p = on;
        p.movement.crash.jump_float = i & 1 ? 200 : 0;
        p.movement.crash.jump_weight = i & 2 ? 200 : 100;
        p.movement.crash.jump_height = i & 4 ? 130 : 100;
        Arc arc = jump(50, &p, 100), ntsc = jump(60, &p, 120);
        float height = pal.apex * p.movement.crash.jump_height / 100.0f;
        CHECK(near(arc.apex, height, 0.03f) && arc.reach >= pal.reach * 0.995f && arc.pull <= 61.0f);
        CHECK(near(ntsc.apex, arc.apex, 0.03f) && fabsf(ntsc.time - arc.time) <= 0.03f);
    }

    crash_at(60, &on);
    CHECK(CrashMoveInfo.JUMPFRAMES2 == 18 && CrashMoveInfo.STARJUMPFRAMES == 24);
    crash_at(50, &on);
    CHECK(CrashMoveInfo.JUMPFRAMES2 == 15 && CrashMoveInfo.STARJUMPFRAMES == 20);
    crash_at(60, &retail);
    CHECK(CrashMoveInfo.JUMPFRAMES2 == 18 && CrashMoveInfo.STARJUMPFRAMES == 24);

    struct creature_s *c = &Character[0];
    crash_at(50, &on);
    c->jump = 1;
    c->jump_type = 1;
    GameTimer.frame++;
    nw_air_before(c, &pad);
    nw_air_move(c, &pad);
    CHECK(near(c->obj.mom.y, 7.0f * 0.02f, 0.02f));
    nw_profile_request(&(NwProfile){ 0 });
    nw_gameplay_swap();
    GameTimer.frame++;
    c->jump = 3;
    c->jump_frame = c->jump_frames = 5;
    nw_air_before(c, &pad);
    retail_jump(c, false);
    float fall = c->obj.mom.y;
    nw_air_move(c, &pad);
    CHECK(c->obj.mom.y == fall);
}

static void jump_fall_moves(void)
{
    NwProfile retail = { 0 }, on = neutral_arc(ONLY(jump_fall)), heavy = ONLY(jump_fall);
    heavy.movement.crash.jump_float = 0;
    heavy.movement.crash.jump_weight = 162;
    heavy.movement.crash.jump_height = 113;
    jump_type = 0;
    Arc pal = jump(50, &retail, 100), arc = jump(50, &on, 100), tap = jump(50, &on, 1), ntsc = jump(60, &on, 120);
    CHECK(near(arc.apex, pal.apex, 0.03f) && near(arc.reach, pal.reach, 0.05f) && arc.early > pal.early);
    CHECK(near(tap.apex, arc.apex, 0.001f) && near(ntsc.apex, arc.apex, 0.03f) && fabsf(ntsc.time - arc.time) <= 0.03f);
    Arc tuned = jump(50, &heavy, 100);
    CHECK(near(tuned.apex, pal.apex * 1.13f, 0.03f) && tuned.time < arc.time && tuned.reach >= pal.reach * 0.995f);
    jump_type = 1;

    for (jump_boing = 1; jump_boing <= 2; jump_boing++) {
        Arc held = jump(50, &retail, 100), off = jump(50, &retail, 0);
        arc = jump(50, &on, 100);
        Arc let = jump(50, &on, 0);
        CHECK(near(arc.apex, held.apex, 0.03f) && near(arc.reach, held.reach, 0.05f) && arc.early > held.early);
        CHECK(let.apex >= off.apex * 0.995f && let.apex < arc.apex && jump(50, &on, 3).apex >= let.apex);
        tuned = jump(50, &heavy, 100);
        Arc tuned_let = jump(50, &heavy, 0);
        CHECK(near(tuned.apex, held.apex * 1.13f, 0.03f) && tuned.reach >= held.reach * 0.995f);
        CHECK(tuned_let.apex >= off.apex * 1.13f * 0.995f && tuned.pull <= 61.0f);
        ntsc = jump(60, &on, 120);
        CHECK(near(ntsc.apex, arc.apex, 0.03f) && fabsf(ntsc.time - arc.time) <= 0.03f);
    }
    jump_boing = 0;

    static const float want[4] = { 18.0f, 27.0f, 27.0f * 1.62f, 54.0f };
    struct creature_s *c = &Character[0];
    for (int hz = 50; hz <= 60; hz += 10) {
        float dt = 1.0f / hz;
        for (int i = 0; i < 4; i++) {
            const NwProfile *p = i == 0 ? &retail : i == 1 ? &on : &heavy;
            crash_at(hz, p);
            c->jump = 3;
            c->slam = i == 3 ? 2 : 1;
            c->obj.mom.y = -0.05f;
            GameTimer.frame++;
            nw_air_before(c, &pad);
            c->obj.mom.y += GRAVITY * (i == 3 ? 3.0f : 1.0f);
            nw_air_move(c, &pad);
            CHECK(near((-0.05f - c->obj.mom.y) / (dt * dt), want[i], 0.01f));
        }
        crash_at(hz, &heavy);
        c->jump = 3;
        c->slam = 1;
        c->obj.mom.y = 0.1f;
        GameTimer.frame++;
        nw_air_before(c, &pad);
        c->obj.mom.y += GRAVITY * 2.0f;
        float rise = c->obj.mom.y;
        nw_air_move(c, &pad);
        CHECK(c->obj.mom.y == rise);
    }
}

static void retail_double(struct creature_s *c)
{
    if (c->jump == 3 && (Game.powerbits & 2) && (pad.paddata & 0x40) && c->obj.mom.y > -0.099999994f) {
        c->jump = 4;
        c->jump_frame = 0;
        c->jump_frames = CrashMoveInfo.JUMPFRAMES0;
        c->obj.mom.x = c->obj.mom.z = 0.0f;
    }
    c->obj.mom.y += GRAVITY;
}

/* jump 0: off a ledge. */
static int air_jump_at(float fall, signed char jump, u8 allow_jump)
{
    struct creature_s *c = &Character[0];
    c->jump = jump;
    c->jump_frame = c->jump_frames = 5;
    c->allow_jump = allow_jump;
    c->obj.mom.y = fall;
    pad.paddata = pad.paddata_db = 0x40;
    GameTimer.frame++;
    nw_air_before(c, &pad);
    retail_double(c);
    nw_air_move(c, &pad);
    return c->jump;
}

static void air_jump(void)
{
    NwProfile retail = { 0 }, on = ONLY(air_jump), p;
    u8 powers = Game.powerbits;
    crash_at(50, &on);
    Game.powerbits = 2;
    CHECK(air_jump_at(-0.05f, 3, 0) == 4 && air_jump_at(-0.3f, 3, 0) == 4);
    CHECK(air_jump_at(-0.3f, 0, 0) == 4 && air_jump_at(-0.05f, 6, 0) == 4);
    plr_rebound = 1;
    CHECK(air_jump_at(-0.05f, 6, 0) == 6 && air_jump_at(-0.3f, 6, 0) == 6);
    plr_rebound = 0;
    CHECK(air_jump_at(-0.05f, 0, 5) == 0 && air_jump_at(-0.3f, 2, 0) == 2);
    Character[0].slam = 1;
    CHECK(air_jump_at(-0.3f, 3, 0) == 3 && near(Character[0].obj.mom.y, -0.3f + GRAVITY, 1e-6f));
    Character[0].slam = 0;
    Game.powerbits = 0;
    CHECK(air_jump_at(-0.3f, 3, 0) == 3 && near(Character[0].obj.mom.y, -0.3f + GRAVITY, 1e-6f));
    p = on;
    p.movement.crash.air_jump_free = true;
    crash_at(50, &p);
    CHECK(air_jump_at(-0.3f, 3, 0) == 4 && Game.powerbits == 0);
    Game.powerbits = 2;
    p = on;
    p.movement.crash.air_jump_ledge = false;
    p.movement.crash.air_jump_fall = 8;
    crash_at(50, &p);
    CHECK(air_jump_at(-0.05f, 0, 0) == 0);
    CHECK(air_jump_at(-0.15f, 3, 0) == 4 && air_jump_at(-0.2f, 3, 0) == 3);
    p = neutral_arc(on);
    p.movement.crash.jump_fall = true;
    crash_at(50, &p);
    CHECK(air_jump_at(-0.3f, 0, 0) == 4 && near(Character[0].obj.mom.y, 7.0f * 0.02f, 0.02f));
    crash_at(50, &retail);
    CHECK(air_jump_at(-0.05f, 3, 0) == 4 && air_jump_at(-0.3f, 3, 0) == 3 && air_jump_at(-0.05f, 0, 0) == 0);
    Game.powerbits = powers;
}

static int ground_slam_at(const NwProfile *p, u8 ground, s32 jump_frame)
{
    struct creature_s *c = &Character[0];
    crash_at(60, p);
    c->obj.ground = ground;
    c->jump = 2;
    c->jump_frame = jump_frame;
    c->jump_frames = 18;
    c->ok_slam = 1;
    nw_fix_ground_slam(c);
    return c->ok_slam;
}

static void ground_slam(void)
{
    NwProfile retail = { 0 }, fixed = { .bug_fixes = true };
    CHECK(ground_slam_at(&retail, 3, 18) == 1 && ground_slam_at(&retail, 2, 18) == 1);
    CHECK(ground_slam_at(&fixed, 3, 18) == 0 && ground_slam_at(&fixed, 2, 18) == 0);
    CHECK(ground_slam_at(&fixed, 0, 18) == 1 && ground_slam_at(&fixed, 3, 10) == 1);
    crash_at(60, &retail);
}

static float finish_top_at(const NwProfile *p, short character, short vehicle)
{
    struct creature_s *c = &Character[0];
    crash_at(60, p);
    VEHICLECONTROL = vehicle != -1;
    c->obj.character = character;
    c->obj.vehicle = vehicle;
    c->obj.max.y = 0.9f;
    c->obj.top = 0.45f;
    CHECK(nw_fix_finish_top(&c->obj) == 0.45f);
    return c->obj.top;
}

static void space_stations(void)
{
    static TerrainSetType set;
    static TerrainSituType situs[0x800];
    static const struct nuvec_s at[] = { { -14.860422f, 7.1e-15f, 28.568737f }, { 32.109058f, 0.0f, -0.205634f },
                                         { 0.0f, -42.916565f, 0.0f }, { 5.0f, 0.0f, 5.0f } };
    TerrainSetType *was_terr = CurTerr;
    s32 was_level = Level;
    for (int i = 0; i < 0x800; i++) {
        situs[i].type = -1;
    }
    for (int i = 0; i < 4; i++) {
        situs[i].type = 0;
        situs[i].Location = at[i];
    }
    situs[4].type = 1;
    situs[4].Location = at[0];
    set.terr = situs;
    CurTerr = &set;
    Level = 0x1A;
    nw_profile_apply(&(NwProfile){ 0 });
    nw_fix_space_stations_before();
    CHECK(situs[0].type == 0 && situs[1].type == 0);
    nw_fix_space_stations_after();
    nw_profile_apply(&(NwProfile){ .bug_fixes = true });
    nw_fix_space_stations_before();
    CHECK(situs[0].type == -1 && situs[1].type == -1);
    CHECK(situs[2].type == 0 && situs[3].type == 0 && situs[4].type == 1);
    nw_fix_space_stations_after();
    CHECK(situs[0].type == 0 && situs[1].type == 0 && situs[2].type == 0 && situs[4].type == 1);
    Level = 0x12;
    nw_fix_space_stations_before();
    CHECK(situs[0].type == 0 && situs[1].type == 0);
    nw_fix_space_stations_after();
    nw_profile_apply(&(NwProfile){ 0 });
    CurTerr = was_terr;
    Level = was_level;
}

extern u64 LBIT;

static bool slice_list_has_legs(void)
{
    for (int n = 0; LDATA->clist[n] != 0xFF; n++) {
        if (LDATA->clist[n] == 0xA8) {
            return true;
        }
    }
    return false;
}

static u64 slice_cut_levbits(void)
{
    for (const struct animlist *a = CData[0].anim; a->file; a++) {
        if (a->action == 0x10 && strcmp(a->file, "f\\cuttop") == 0) {
            return a->levbits;
        }
    }
    return 0;
}

static void slice_models(void)
{
    struct ldata_s *was_ldata = LDATA;
    s32 was_level = Level;
    u64 was_lbit = LBIT, cut = slice_cut_levbits();
    const s32 levels[] = { 0x11, 0x1E, 0x0A };
    CHECK(cut != 0);
    for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); i++) {
        Level = levels[i];
        LBIT = (u64)1 << Level;
        LDATA = &LData[Level];
        u8 *list = LDATA->clist;
        nw_profile_apply(&(NwProfile){ 0 });
        nw_fix_slice_models_before();
        CHECK(LDATA->clist == list && slice_cut_levbits() == cut);
        nw_fix_slice_models_after();
        nw_profile_apply(&(NwProfile){ .bug_fixes = true });
        nw_fix_slice_models_before();
        CHECK(slice_list_has_legs() && (slice_cut_levbits() & LBIT));
        CHECK(Level == 0x0A ? LDATA->clist == list : LDATA->clist != list && LDATA->clist[0] == list[0]);
        nw_fix_slice_models_after();
        CHECK(LDATA->clist == list && slice_cut_levbits() == cut);
    }
    nw_profile_apply(&(NwProfile){ 0 });
    LDATA = was_ldata;
    Level = was_level;
    LBIT = was_lbit;
}

static bool space_clock_left(const NwProfile *p, bool progress)
{
    struct creature_s *clock = &Character[1];
    nw_profile_apply(p);
    clock->on = 1;
    clock->off_wait = 0;
    clock->obj.character = 0x76;
    clock->obj.parent = clock;
    clock->obj.dead = 0;
    clock_ok = 1;
    nw_fix_space_clock(progress);
    return clock->on && clock_ok;
}

static void space_clock(void)
{
    struct creature_s was = Character[1];
    s32 was_ok = clock_ok;
    NwProfile retail = { 0 }, fixed = { .bug_fixes = true };
    CHECK(space_clock_left(&retail, true) && space_clock_left(&fixed, false));
    CHECK(!space_clock_left(&fixed, true) && Character[1].off_wait == 2 && clock_ok == 0);
    nw_profile_apply(&retail);
    Character[1] = was;
    clock_ok = was_ok;
}

static void finish_top(void)
{
    struct creature_s *was = player;
    NwProfile retail = { 0 }, fixed = { .bug_fixes = true };
    player = &Character[0];
    CHECK(finish_top_at(&retail, 0, -1) == 0.45f && finish_top_at(&retail, 1, -1) == 0.45f);
    CHECK(finish_top_at(&fixed, 0, -1) == 0.9f && finish_top_at(&fixed, 1, -1) == 0.9f);
    CHECK(finish_top_at(&fixed, 0, 3) == 0.45f);
    crash_at(60, &retail);
    player = was;
}

static void loop(float side, float forward, float target)
{
    struct creature_s *c = &Character[0];
    float friction = NW_HZ(0.0072f, 0.005f);
    c->obj.mom.x = side;
    c->obj.mom.z = forward;
    c->obj.pad_speed = target > 0.0f ? 0.5f : 0.0f;
    in_speed = target;
    in_f_friction = in_s_friction = friction;
    GameTimer.frame++;
    MoveLoopXZ(&c->obj, &c->obj.thdg);
    CHECK(in_speed == target && in_f_friction == friction && in_s_friction == friction);
}

static float loop_forward(float forward, float target)
{
    loop(0.0f, forward, target);
    return Character[0].obj.mom.z;
}

static float loop_side(float side)
{
    loop(side, 0.0f, 0.0f);
    return Character[0].obj.mom.x;
}

static void jump_distance(void)
{
    NwProfile retail = { 0 }, on = ONLY(jump_distance);
    float walk = 0.03f, run = 0.072f, step = 0.0072f;
    crash_at(50, &on);
    Character[0].jump = 3;
    CHECK(near(loop_forward(0.0f, walk), 2.0f * step, 1e-5f));
    CHECK(near(loop_forward(0.06f, walk), run, 1e-5f));
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - step, 1e-5f));
    Character[0].slam = 1;
    CHECK(near(loop_forward(0.0f, walk), step, 1e-5f));
    Character[0].slam = 0;
    Character[0].obj.ground = 1;
    CHECK(near(loop_forward(0.0f, walk), step, 1e-5f));
    on.movement.crash.air_accel = 400;
    crash_at(50, &on);
    Character[0].jump = 3;
    CHECK(near(loop_forward(0.0f, walk), 4.0f * step, 1e-5f));
    crash_at(50, &retail);
    Character[0].jump = 3;
    CHECK(near(loop_forward(0.0f, walk), step, 1e-5f) && near(loop_forward(0.06f, walk), 0.06f - step, 1e-5f));
}

static void air_momentum(void)
{
    NwProfile retail = { 0 }, on = ONLY(air_momentum);
    float step = 0.0072f;
    float slow = step * (100 - on.movement.crash.air_drift) / 100.0f;
    crash_at(50, &on);
    Character[0].jump = 3;
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - slow, 1e-5f));
    CHECK(near(loop_forward(0.0f, 0.072f), step, 1e-5f));
    Character[0].jump = 0;
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - slow, 1e-5f));
    Character[0].slam = 2;
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - step, 1e-5f));
    Character[0].slam = 0;
    Character[0].obj.ground = 1;
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - step, 1e-5f));
    on.movement.crash.air_drift = 100;
    crash_at(50, &on);
    CHECK(loop_forward(0.05f, 0.0f) == 0.05f);
    crash_at(50, &retail);
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - step, 1e-5f));
}

static float dash_frame(float forward)
{
    nw_air_move(&Character[0], &pad);
    return loop_forward(forward, 0.072f);
}

static void dash_jump(void)
{
    NwProfile retail = { 0 }, on = ONLY(dash_jump);
    on.movement.crash.dash_kept = 100;
    float step = 0.0072f;
    struct creature_s *c = &Character[0];
    for (int sprint = 0; sprint <= 2; sprint++) {
        if (sprint == 2) {
            on.movement.crash.dash_kept = 50;
        }
        crash_at(50, &on);
        c->obj.ground = 1;
        nw_air_move(c, &pad);
        GameTimer.frame++;
        c->obj.ground = 0;
        c->jump = 1;
        c->sprint = sprint != 0;
        float after = sprint == 0 ? 0.08f - step : sprint == 1 ? 0.08f + step : 0.084f;
        CHECK(near(dash_frame(0.08f), after, 1e-5f));
        c->jump = 3;
        c->jump_frame = 5;
        c->sprint = 0;
        CHECK(near(dash_frame(0.08f), after, 1e-5f));
        c->obj.ground = 1;
        CHECK(near(dash_frame(0.08f), 0.08f - step, 1e-5f));
    }
    crash_at(50, &retail);
    nw_air_move(c, &pad);
    GameTimer.frame++;
    c->jump = 1;
    c->sprint = 1;
    CHECK(near(dash_frame(0.08f), 0.08f - step, 1e-5f));
}

static void run_speed(void)
{
    NwProfile retail = { 0 }, on = ONLY(run_speed);
    crash_at(60, &on);
    CHECK(CrashMoveInfo.RUNSPEED == 0.060000002f * 1.2f && CrashMoveInfo.SPRINTSPEED == 0.080000006f * 1.2f);
    crash_at(50, &on);
    CHECK(CrashMoveInfo.RUNSPEED == 0.072f * 1.2f && CrashMoveInfo.SPRINTSPEED == 0.096f * 1.2f);
    float run = CrashMoveInfo.RUNSPEED, step = 0.0072f;
    Character[0].obj.ground = 1;
    CHECK(near(loop_forward(0.0f, run), step * 1.5f, 1e-5f));
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - step, 1e-5f));
    Character[0].obj.surface_type = 1; /* ice */
    CHECK(near(loop_forward(0.0f, run), step, 1e-5f));
    Character[0].obj.surface_type = 0;
    Character[0].obj.ground = 0;
    CHECK(near(loop_forward(0.0f, run), step, 1e-5f));

    static struct CharacterModel crash;
    static struct animlist run_anim = { .speed = 1.3f }, walk_anim = { .speed = 1.2f };
    crash.animlist[0x3A] = &run_anim;
    crash.animlist[0x74] = &walk_anim;
    Character[0].obj.model = &crash;
    nw_ground_animate(&Character[0]);
    CHECK(run_anim.speed == 1.3f * 1.2f && walk_anim.speed == 1.2f);
    on.movement.crash.run_top = 150;
    on.movement.crash.run_accel = 300;
    crash_at(50, &on);
    CHECK(CrashMoveInfo.RUNSPEED == 0.072f * 1.5f);
    Character[0].obj.ground = 1;
    CHECK(near(loop_forward(0.0f, CrashMoveInfo.RUNSPEED), step * 3.0f, 1e-5f));
    Character[0].obj.model = &crash;
    nw_ground_animate(&Character[0]);
    CHECK(run_anim.speed == 1.3f * 1.5f);
    crash_at(50, &retail);
    CHECK(CrashMoveInfo.RUNSPEED == 0.072f && CrashMoveInfo.SPRINTSPEED == 0.096f);
    Character[0].obj.model = &crash;
    nw_ground_animate(&Character[0]);
    CHECK(run_anim.speed == 1.3f);
}

static void grip(void)
{
    NwProfile retail = { 0 }, on = ONLY(grip);
    float step = 0.0072f;
    crash_at(50, &on);
    Character[0].obj.ground = 1;
    CHECK(near(loop_side(0.05f), 0.05f - 1.75f * step, 1e-5f));
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - 1.8f * step, 1e-5f));
    CHECK(near(loop_forward(-0.05f, 0.072f), -0.05f + 1.8f * step, 1e-5f));
    CHECK(near(loop_forward(0.0f, 0.072f), step, 1e-5f));
    Character[0].obj.surface_type = 1;
    CHECK(near(loop_side(0.05f), 0.05f - step, 1e-5f));
    Character[0].obj.surface_type = 0;
    Character[0].obj.ground = 0;
    CHECK(near(loop_side(0.05f), 0.05f - step, 1e-5f));
    on.movement.crash.grip_turn = 500;
    on.movement.crash.grip_brake = 400;
    crash_at(50, &on);
    Character[0].obj.ground = 1;
    CHECK(near(loop_side(0.05f), 0.05f - 5.0f * step, 1e-5f));
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - 4.0f * step, 1e-5f));
    crash_at(50, &retail);
    Character[0].obj.ground = 1;
    CHECK(near(loop_side(0.05f), 0.05f - step, 1e-5f) && near(loop_forward(0.05f, 0.0f), 0.05f - step, 1e-5f));
}

static void long_spin(void)
{
    NwProfile retail = { 0 }, on = ONLY(long_spin);
    crash_at(50, &on);
    CHECK(CrashMoveInfo.SPINFRAMES == 20);
    crash_at(60, &on);
    CHECK(CrashMoveInfo.SPINFRAMES == 24);
    on.movement.crash.spin_ms = 600;
    crash_at(60, &on);
    CHECK(CrashMoveInfo.SPINFRAMES == 36);
    crash_at(60, &retail);
    CHECK(CrashMoveInfo.SPINFRAMES == 20);
    CrashMoveInfo.SPINFRAMES = 30;
    nw_profile_apply(&on);
    CHECK(CrashMoveInfo.SPINFRAMES == 30);
    CrashMoveInfo.SPINFRAMES = 20;
}

static float slide_frame(bool crouch)
{
    struct creature_s *c = &Character[0];
    pad.paddata = crouch ? 0x20 : 0;
    nw_ground_before(c, &pad);
    if (c->slide && --c->slide == 0) {
        c->crawl = crouch;
        c->obj.mom.x = c->obj.mom.z = 0.0f;
    }
    nw_ground_after(c);
    return c->obj.mom.z;
}

static void slide(void)
{
    NwProfile retail = { 0 }, on = ONLY(slide);
    on.movement.crash.slide_speed = 140;
    on.movement.crash.slide_ms = 400;
    on.movement.crash.slide_keep = true;
    on.movement.crash.slide_cancel = true;
    struct creature_s *c = &Character[0];
    crash_at(60, &on);
    CHECK(CrashMoveInfo.SLIDEFRAMES == 24 && CrashMoveInfo.SLIDESPEED == 0.080000006f * 1.4f);
    crash_at(50, &on);
    CHECK(CrashMoveInfo.SLIDEFRAMES == 20 && CrashMoveInfo.SLIDESPEED == 0.096f * 1.4f);
    c->slide = 20;
    c->obj.mom.z = 0.11f;
    CHECK(slide_frame(true) == 0.11f && slide_frame(false) == 0.11f && c->slide == 18);
    c->slide = 5;
    CHECK(slide_frame(false) == 0.11f && c->slide == 0 && !c->crawl);
    c->slide = 1;
    CHECK(slide_frame(true) == 0.0f && c->crawl);
    on.movement.crash.slide_keep = false;
    on.movement.crash.slide_cancel = false;
    crash_at(50, &on);
    c->slide = 12;
    c->obj.mom.z = 0.11f;
    CHECK(slide_frame(false) == 0.11f && c->slide == 11);
    c->slide = 1;
    CHECK(slide_frame(false) == 0.0f);
    crash_at(50, &retail);
    CHECK(CrashMoveInfo.SLIDEFRAMES == 25 && CrashMoveInfo.SLIDESPEED == 0.096f);
    c->slide = 1;
    c->obj.mom.z = 0.11f;
    CHECK(slide_frame(false) == 0.0f);

    /* Each level's LoadCharacterModels sets the length from his animation: 23 frames at 50 Hz, 28 at 60. */
    crash_at(50, &on);
    CrashMoveInfo.SLIDEFRAMES = 23;
    nw_ground_loaded();
    CHECK(CrashMoveInfo.SLIDEFRAMES == 20);
    nw_profile_request(&retail);
    nw_gameplay_swap();
    CHECK(CrashMoveInfo.SLIDEFRAMES == 23);
    nw_hz_set(60);
    CrashMoveInfo.SLIDEFRAMES = 28;
    nw_ground_loaded();
    CHECK(CrashMoveInfo.SLIDEFRAMES == 28);
    nw_profile_apply(&on);
    CHECK(CrashMoveInfo.SLIDEFRAMES == 24);
    CrashMoveInfo.SLIDEFRAMES = 28;
    nw_ground_loaded();
    CHECK(CrashMoveInfo.SLIDEFRAMES == 24);
    nw_profile_apply(&retail);
    CHECK(CrashMoveInfo.SLIDEFRAMES == 28);
    CrashMoveInfo.SLIDEFRAMES = 25;
    nw_ground_loaded();
    CHECK(CrashMoveInfo.SLIDEFRAMES == 25);

    static const struct {
        int kept;
        bool slid;
        float slow, fast;
    } jumps[] = {
        { 50, true, 0.0972f, 0.1128f },
        { 100, true, 0.0972f, 0.1272f },
        { 100, false, 0.0828f, 0.1128f },
        { 0, true, 0.0828f, 0.1128f },
    };
    for (size_t i = 0; i < sizeof(jumps) / sizeof(jumps[0]); i++) {
        NwProfile p = ONLY(slide);
        p.movement.crash.slide_jump = jumps[i].kept;
        crash_at(50, &p);
        c->obj.ground = 1;
        c->slide = jumps[i].slid ? 10 : 0;
        c->crawl = !jumps[i].slid;
        c->obj.mom.z = 0.13f;
        nw_air_move(c, &pad);
        GameTimer.frame++;
        nw_air_before(c, &pad);
        c->slide = c->crawl = 0;
        c->jump = 1;
        c->jump_type = 0;
        c->jump_frame = 0;
        c->obj.ground = 0;
        nw_air_move(c, &pad);
        CHECK(near(loop_forward(0.09f, 0.072f), jumps[i].slow, 1e-4f));
        c->jump = 3;
        nw_air_move(c, &pad);
        CHECK(near(loop_forward(0.12f, 0.072f), jumps[i].fast, 1e-4f));
        c->obj.ground = 1;
        nw_air_move(c, &pad);
        CHECK(near(loop_forward(0.12f, 0.072f), 0.1128f, 1e-4f));
    }
}

static void slide_steer(void)
{
    NwProfile retail = { 0 }, on = ONLY(slide);
    struct creature_s *c = &Character[0];
    u16 right = (u16)NuAtan2D(1.0f, 0.0f);
    on.movement.crash.slide_steer = 180;
    crash_at(50, &on);
    GameCam[0].yrot = 0;
    c->slide = 10;
    c->obj.pad_dx = 1.0f;
    loop_forward(0.11f, 0.11f);
    CHECK(c->obj.thdg == 655);
    for (int i = 0; i < 30; i++) {
        loop_forward(0.11f, 0.11f);
    }
    CHECK(c->obj.thdg == right);
    c->obj.pad_dx = -1.0f;
    loop_forward(0.11f, 0.11f);
    CHECK(c->obj.thdg == right - 655);
    loop_forward(0.11f, 0.0f);
    CHECK(c->obj.thdg == right - 655);
    c->slide = 0;
    loop_forward(0.11f, 0.11f);
    CHECK(c->obj.thdg == right - 655);

    crash_at(60, &on);
    c->slide = 10;
    c->obj.pad_dx = 1.0f;
    loop_forward(0.11f, 0.11f);
    CHECK(c->obj.thdg == 546);
    on.movement.crash.slide_steer = 0;
    crash_at(50, &on);
    c->slide = 10;
    c->obj.pad_dx = 1.0f;
    loop_forward(0.11f, 0.11f);
    CHECK(c->obj.thdg == 0);
    crash_at(50, &retail);
    c->slide = 10;
    c->obj.pad_dx = 1.0f;
    loop_forward(0.11f, 0.11f);
    CHECK(c->obj.thdg == 0);
}

static void spin_move(void)
{
    struct creature_s *c = &Character[0];
    nw_slide_spin_before(c, &pad);
    if (c->spin && c->spin_frame < c->spin_frames) {
        c->spin_frame++;
    }
    if (!c->spin && (pad.paddata & 0x80) && !c->slide && !c->crawl) {
        c->spin = 1;
        c->spin_frame = 0;
        c->spin_frames = CrashMoveInfo.SPINFRAMES + CrashMoveInfo.SPINRESETFRAMES;
    }
    nw_slide_spin_after(c);
}

static void spin_slide(const NwProfile *p)
{
    struct creature_s *c = &Character[0];
    crash_at(50, p);
    c->obj.ground = 1;
    c->slide = 10;
    c->obj.mom.z = 0.11f;
    pad.paddata = 0;
    GameTimer.frame++;
    spin_move();
}

static void slide_spin(void)
{
    NwProfile retail = { 0 }, on = ONLY(slide_spin);
    struct creature_s *c = &Character[0];
    on.movement.crash.slide_spin_kept = 100;
    on.movement.crash.slide_spin_late_ms = 150;
    on.movement.crash.slide_spin_steer = 0;
    on.movement.crash.slide_spin_lean = 25;
    spin_slide(&on);
    pad.paddata = 0x80;
    GameTimer.frame++;
    spin_move();
    CHECK(c->slide == 0 && c->spin == 1 && c->spin_frame == 0);
    CHECK(near(loop_forward(0.11f, 0.072f), 0.11f, 1e-5f));
    spin_move();
    CHECK(near(loop_forward(0.08f, 0.072f), 0.1016f, 1e-5f));
    spin_move();
    c->obj.thdg = 0x4000;
    loop_forward(0.11f, 0.072f);
    CHECK(c->obj.thdg == 0);
    spin_move();
    for (int i = 0; i < 4; i++) {
        loop_forward(0.11f, 0.072f);
        spin_move();
    }
    nw_slide_spin_lean(c, 1);
    CHECK(c->obj.xrot == 4551 && c->obj.zrot == 0);
    nw_slide_spin_unlean();
    CHECK(c->obj.xrot == 0 && c->obj.zrot == 0);
    while (c->spin_frame < CrashMoveInfo.SPINFRAMES) {
        loop_forward(0.11f, 0.072f);
        spin_move();
    }
    nw_slide_spin_lean(c, 1);
    CHECK(c->obj.xrot == 0);
    CHECK(near(loop_forward(0.11f, 0.072f), 0.11f - 0.0072f, 1e-5f));

    on.movement.crash.slide_spin_steer = 50;
    on.movement.crash.slide_spin_lean = 0;
    on.movement.crash.slide_spin_bank = 15;
    spin_slide(&on);
    c->slide = 0;
    c->crawl = 1;
    for (int i = 0; i < 3; i++) {
        GameTimer.frame++;
        spin_move();
    }
    pad.paddata = 0x80;
    GameTimer.frame++;
    spin_move();
    CHECK(c->spin == 1 && c->crawl == 0);
    c->obj.thdg = 0x4000;
    loop_forward(0.11f, 0.072f);
    CHECK(c->obj.thdg > 0x800 && c->obj.thdg < 0x1000);
    spin_move();
    for (int i = 0; i < 4; i++) {
        c->obj.thdg = 0x4000;
        loop_forward(0.11f, 0.072f);
        spin_move();
    }
    u16 turned = c->obj.thdg;
    nw_slide_spin_lean(c, 1);
    CHECK(turned > 0x1000 && turned < 0x4000 && c->obj.zrot > 0xF000 && c->obj.zrot < 0xFF00);
    nw_slide_spin_unlean();

    spin_slide(&on);
    c->slide = 0;
    c->crawl = 1;
    for (int i = 0; i < 9; i++) {
        GameTimer.frame++;
        spin_move();
    }
    pad.paddata = 0x80;
    GameTimer.frame++;
    spin_move();
    CHECK(c->spin == 0 && c->crawl == 1);

    on.movement.crash.slide_spin_jump = 100;
    spin_slide(&on);
    pad.paddata = 0x80;
    GameTimer.frame++;
    spin_move();
    loop_forward(0.11f, 0.072f);
    c->jump = 1;
    c->jump_frame = 0;
    spin_move();
    c->obj.ground = 0;
    c->jump_frame = 1;
    CHECK(near(loop_forward(0.09f, 0.072f), 0.0972f, 1e-5f));
    spin_move();
    CHECK(near(loop_forward(0.0f, 0.0f), 0.0f, 1e-5f));
    spin_move();
    c->obj.ground = 1;
    spin_move();
    c->obj.ground = 0;
    CHECK(near(loop_forward(0.09f, 0.072f), 0.0828f, 1e-5f));

    spin_slide(&retail);
    pad.paddata = 0x80;
    GameTimer.frame++;
    spin_move();
    CHECK(c->slide == 10 && c->spin == 0);
    pad.paddata = 0;
}

static void coco_jump(void)
{
    NwProfile retail = { 0 }, on = COCO_ONLY(jump_fall), his = neutral_arc(ONLY(jump_fall));
    jump_character = 1;
    for (jump_type = 1; jump_type <= 2; jump_type++) {
        Arc pal = jump(50, &retail, 100), arc = jump(50, &on, 100), ntsc = jump(60, &on, 120);
        CHECK(near(arc.apex, pal.apex, 0.05f) && near(arc.reach, pal.reach, 0.05f));
        CHECK(fabsf(arc.time - pal.time) <= 0.05f && arc.early > pal.early && arc.pull <= 61.0f);
        CHECK(near(ntsc.apex, arc.apex, 0.03f) && fabsf(ntsc.time - arc.time) <= 0.03f);
        Arc crash = jump(50, &his, 100);
        CHECK(crash.apex == pal.apex && crash.reach == pal.reach && crash.time == pal.time);
    }
    jump_type = 1;
    on.movement.coco.jump_height = 130;
    CHECK(near(jump(50, &on, 100).apex, jump(50, &retail, 100).apex * 1.3f, 0.03f));
    on.movement.coco.jump_height = 100;
    Arc coco = jump(50, &on, 100);
    jump_character = 0;
    Arc crash = jump(50, &his, 100), pal = jump(50, &retail, 100), off = jump(50, &on, 100);
    CHECK(coco.apex == crash.apex && coco.time == crash.time);
    CHECK(off.apex == pal.apex && off.reach == pal.reach && off.time == pal.time);
    crash_at(60, &on);
    CHECK(CocoMoveInfo.JUMPFRAMES2 == 18 && CrashMoveInfo.JUMPFRAMES2 == 18);

    float step = 0.0072f;
    on = COCO_ONLY(jump_distance);
    coco_at(50, &on);
    Character[0].jump = 3;
    CHECK(near(loop_forward(0.05f, 0.024f), 0.05f + step * 1.15f, 1e-5f));
    on = COCO_ONLY(air_momentum);
    coco_at(50, &on);
    Character[0].jump = 3;
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f, 1e-5f));
    his = ONLY(air_momentum);
    coco_at(50, &his);
    Character[0].jump = 3;
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - step, 1e-5f));
    on = COCO_ONLY(dash_jump);
    coco_at(50, &on);
    struct creature_s *c = &Character[0];
    c->obj.ground = 1;
    nw_air_move(c, &pad);
    GameTimer.frame++;
    c->obj.ground = 0;
    c->jump = 1;
    c->sprint = 1;
    CHECK(near(dash_frame(0.08f), 0.08f + step, 1e-5f));
    c->jump = 3;
    c->sprint = 0;
    CHECK(near(dash_frame(0.088f), 0.089999996f, 1e-5f));
}

void MoveCOCO(struct creature_s *plr, struct nupad_s *pad);

static struct creature_s *coco_air(int hz, const NwProfile *p, float rise)
{
    coco_at(hz, p);
    struct creature_s *c = &Character[0];
    c->minfo = &CocoMoveInfo;
    c->jump = 3;
    c->jump_type = 1;
    c->jump_frames = c->jump_frame = CocoMoveInfo.JUMPFRAMES0;
    c->ok_slam = 1;
    c->obj.mom = (struct nuvec_s){ 0.01f, rise, 0.02f };
    c->obj.pos = (struct nuvec_s){ 0.0f, 5.0f, 0.0f };
    GameTimer.frame = 1000;
    Cursor.menu = 0;
    fadeval = 0;
    pad.paddata = pad.paddata_db = 0x40;
    MoveCOCO(c, &pad);
    return c;
}

static void coco_double_jump(void)
{
    NwProfile retail = { 0 }, on = COCO_ONLY(double_jump), crash = { .movement = NW_MOVEMENT_RETAIL };
    crash.movement.crash.air_jump = crash.movement.crash.air_jump_free = true;
    u8 powers = Game.powerbits;
    for (int hz = 50; hz <= 60; hz += 10) {
        Game.powerbits = (u8)(powers | 2);
        struct creature_s *c = coco_air(hz, &on, 0.0f);
        CHECK(c->jump == 4 && c->jump_frame == 0 && c->jump_frames == CocoMoveInfo.JUMPFRAMES0);
        CHECK(c->obj.mom.x == 0.0f && c->obj.mom.z == 0.0f && c->jump_type == 2);
        int frames = 0;
        while (c->jump == 4 && frames < 100) {
            MoveCOCO(c, &pad);
            frames++;
        }
        CHECK(c->jump == 5 && c->jump_frames == CocoMoveInfo.JUMPFRAMES2 &&
              frames == CocoMoveInfo.JUMPFRAMES2 - CocoMoveInfo.JUMPFRAMES0 + 1);
        c = coco_air(hz, &on, 0.0f);
        pad.paddata = 0;
        MoveCOCO(c, &pad);
        CHECK(c->jump == 5 && c->jump_frames == CocoMoveInfo.JUMPFRAMES0 && c->obj.mom.y > 0.0f);
        CHECK(coco_air(hz, &retail, 0.0f)->jump == 3);
        CHECK(coco_air(hz, &crash, 0.0f)->jump == 3);
        CHECK(coco_air(hz, &on, NW_HZ(-0.1f, -0.085f))->jump == 3);
        CHECK(coco_air(hz, &on, NW_HZ(-0.09f, -0.075f))->jump == 4);
        c = coco_air(hz, &on, 0.0f);
        c->jump = 3;
        Cursor.menu = 0x1F;
        MoveCOCO(c, &pad);
        CHECK(c->jump == 3);
        Cursor.menu = 0;
        Game.powerbits = (u8)(powers & ~2);
        CHECK(coco_air(hz, &on, 0.0f)->jump == 3);
        CHECK(Game.powerbits == (u8)(powers & ~2));
    }
    Game.powerbits = powers;
    pad.paddata = pad.paddata_db = 0;
    nw_profile_apply(&retail);
}

static void coco_run(void)
{
    NwProfile retail = { 0 }, on = COCO_ONLY(run_speed), nhanced = { .movement = NW_MOVEMENT_NHANCED };
    float step = 0.0072f;
    on.movement.coco.run_top = 120;
    coco_at(60, &on);
    CHECK(CocoMoveInfo.RUNSPEED == 0.060000002f * 1.2f && CocoMoveInfo.SPRINTSPEED == 0.080000006f * 1.2f);
    CHECK(CrashMoveInfo.RUNSPEED == 0.060000002f);
    coco_at(50, &on);
    CHECK(CocoMoveInfo.RUNSPEED == 0.072f * 1.2f && CocoMoveInfo.SPRINTSPEED == 0.096f * 1.2f);
    Character[0].obj.ground = 1;
    CHECK(near(loop_forward(0.0f, CocoMoveInfo.RUNSPEED), step * 1.5f, 1e-5f));

    static struct CharacterModel coco;
    static struct animlist run_anim = { .speed = 1.2f }, dash_anim = { .speed = 1.2f };
    coco.animlist[0x3A] = &run_anim;
    coco.animlist[0x48] = &dash_anim;
    Character[0].obj.model = &coco;
    nw_ground_animate(&Character[0]);
    CHECK(near(run_anim.speed, 1.2f * 1.44f, 1e-5f) && near(dash_anim.speed, 1.2f * 1.28f, 1e-5f));
    nw_profile_apply(&retail);
    CHECK(CocoMoveInfo.RUNSPEED == 0.06f && CocoMoveInfo.SPRINTSPEED == 0.089999996f);
    nw_ground_animate(&Character[0]);
    CHECK(run_anim.speed == 1.2f && dash_anim.speed == 1.2f);
    CocoMoveInfo.RUNSPEED = 0.5f;
    nw_profile_apply(&on);
    CHECK(CocoMoveInfo.RUNSPEED == 0.5f && CocoMoveInfo.SPRINTSPEED == 0.096f * 1.2f);
    CocoMoveInfo.RUNSPEED = 0.06f;
    coco_at(50, &nhanced);
    CHECK(CocoMoveInfo.RUNSPEED == 0.072f * 1.1f && CocoMoveInfo.SPRINTSPEED == 0.096f * 1.1f);

    on = COCO_ONLY(grip);
    coco_at(50, &on);
    Character[0].obj.ground = 1;
    CHECK(near(loop_side(0.05f), 0.05f - 3.0f * step, 1e-5f));
    CHECK(near(loop_forward(0.05f, 0.0f), 0.05f - 2.0f * step, 1e-5f));
    NwProfile his = ONLY(run_speed);
    his.movement.crash.grip = true;
    coco_at(50, &his);
    Character[0].obj.ground = 1;
    CHECK(CocoMoveInfo.RUNSPEED == 0.06f);
    CHECK(near(loop_forward(0.0f, 0.06f), step, 1e-5f) && near(loop_side(0.05f), 0.05f - step, 1e-5f));
    crash_at(50, &retail);
}

static NwTerI contact;

static bool held(short type, float y, bool below, const unsigned char *flags)
{
    memset(&contact, 0, sizeof(contact));
    contact.hittype = type;
    contact.yscale = 2.0f;
    contact.uhitnorm = (struct nuvec_s){ sqrtf(1.0f - y * y), below ? y : -y, 0.0f };
    contact.hitnorm = contact.uhitnorm;
    nw_edges_impact(flags);
    return contact.uhitnorm.y == 1.0f && contact.hitnorm.y == 1.0f && contact.uhitnorm.x == 0.0f;
}

static void edge_grip(void)
{
    NwProfile retail = { 0 }, on = ONLY(edge_grip);
    on.movement.crash.edge_reach = 75;
    NwTerI *was = TerI;
    unsigned char *own = Character[0].obj.gndflags.chrs, other[2] = { 0 };
    TerI = &contact;
    crash_at(50, &on);
    CHECK(!held(2, 0.5f, true, own));
    Character[0].obj.pos.y = 1.0f;
    CHECK(held(2, 0.5f, true, own) && held(3, 0.5f, true, own) && !held(0x13, 0.5f, true, own));
    CHECK(!held(1, 0.5f, true, own) && !held(2, 0.3f, true, own) && !held(2, 0.5f, false, own));
    CHECK(!held(2, 0.5f, true, other));
    CHECK(!held(2, 0.8f, true, own) && contact.uhitnorm.y == 0.8f);

    for (int rim = 1; rim >= 0; rim--) {
        held(rim ? 2 : 1, 0.5f, true, own);
        own[0] = own[1] = 1;
        GameTimer.frame++;
        nw_edges_scanned(own);
        Character[0].obj.ground = 1;
        own[0] = own[1] = 0;
        GameTimer.frame++;
        nw_edges_scan(own);
        CHECK(own[1] == rim);
    }
    on.movement.crash.edge_reach = 90;
    crash_at(50, &on);
    Character[0].obj.shadow = 2000000.0f; /* no floor at all */
    CHECK(held(2, 0.3f, true, own));
    on.movement.crash.edge_reach = 45;
    crash_at(50, &on);
    Character[0].obj.pos.y = 1.0f;
    CHECK(!held(2, 0.6f, true, own));
    crash_at(50, &retail);
    Character[0].obj.pos.y = 1.0f;
    CHECK(!held(2, 0.5f, true, own));
    TerI = was;
}

static struct nuvec_s rail_left[2] = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 10.0f } };
static struct nuvec_s rail_right[2] = { { 2.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 10.0f } };
static struct nugspline_s spline_left = { 2, sizeof(struct nuvec_s), "left", (char *)rail_left };
static struct nugspline_s spline_right = { 2, sizeof(struct nuvec_s), "right", (char *)rail_right };

static float line_frame(float x, u8 mode, float mom_x)
{
    struct creature_s *c = &Character[0];
    c->obj.pos = (struct nuvec_s){ x, 0.0f, 5.0f };
    c->obj.mom = (struct nuvec_s){ mom_x, 0.0f, 0.05f };
    c->obj.RPos = (RailPosition){ .iRAIL = 0, .iALONG = 0, .fALONG = 0.5f, .fACROSS = x / 2.0f, .mode = mode };
    GameTimer.frame++;
    nw_line2d_hold(c);
    CHECK(near(c->obj.mom.z, 0.05f, 1e-5f));
    return c->obj.mom.x;
}

static void line_2d(void)
{
    NwProfile retail = { 0 }, on = ONLY(line_2d);
    Rail[0] = (struct rail_s){ .pLEFT = &spline_left, .pRIGHT = &spline_right, .edges = 2 };
    crash_at(50, &on);
    CHECK(fabsf(line_frame(1.0f, 4, 0.03f)) < 1e-6f);
    CHECK(near(line_frame(1.04f, 8, 0.03f), -0.04f * 0.25f, 1e-4f));
    CHECK(near(line_frame(1.6f, 4, 0.0f), -0.02f, 1e-5f));
    CHECK(line_frame(1.6f, 1, 0.03f) == 0.03f);
    CHECK(fabsf(line_frame(1.6f, 4, 0.03f)) < 1e-6f);
    Character[0].obj.pad_speed = 0.5f;
    Character[0].obj.thdg = 0x4000;
    CHECK(line_frame(1.7f, 4, 0.03f) == 0.03f);
    Character[0].obj.thdg = 0x1000;
    CHECK(fabsf(line_frame(1.75f, 4, 0.03f)) < 1e-6f);
    Character[0].obj.pad_speed = 0.0f;
    CHECK(fabsf(line_frame(1.75f, 4, 0.03f)) < 1e-6f);
    on.movement.crash.line_pull = 0;
    crash_at(50, &on);
    CHECK(fabsf(line_frame(1.0f, 4, 0.0f)) < 1e-6f && fabsf(line_frame(1.04f, 4, 0.03f)) < 1e-6f);
    crash_at(50, &retail);
    CHECK(line_frame(1.6f, 4, 0.03f) == 0.03f);
    Rail[0] = (struct rail_s){ 0 };
}

static void hazard_hitboxes(void)
{
    NwProfile retail = { 0 }, on = ONLY(hazard_hitboxes);
    static struct obj_s enemy, harmless;
    struct obj_s *crash = &Character[0].obj;
    enemy = (struct obj_s){ .attack = 1, .vulnerable = 2, .RADIUS = 0.5f, .min = { -1.0f, 0.0f, -1.0f },
                            .max = { 1.0f, 1.0f, 1.0f } };
    harmless = (struct obj_s){ .RADIUS = 0.5f };
    pObj[0] = &enemy;
    pObj[1] = &harmless;
    GAMEOBJECTCOUNT = 2;
    crash_at(50, &on);
    nw_hazards_shrink(crash);
    CHECK(enemy.RADIUS == 0.5f * 0.8f && enemy.max.x == 0.8f && enemy.min.z == -0.8f && enemy.max.y == 1.0f);
    CHECK(harmless.RADIUS == 0.5f);
    nw_hazards_restore();
    CHECK(enemy.RADIUS == 0.5f && enemy.max.x == 1.0f && enemy.min.z == -1.0f);
    crash->attack = 2; /* spinning */
    nw_hazards_shrink(crash);
    CHECK(enemy.RADIUS == 0.5f);
    nw_hazards_restore();
    crash->attack = 0;
    nw_hazards_shrink(&harmless);
    CHECK(enemy.RADIUS == 0.5f);
    nw_hazards_restore();
    CHECK(nw_hazards_particle(0.225f) == 0.225f * 0.5f);
    enemy.min.x = 0.0f;
    enemy.max.x = 2.0f;
    nw_hazards_shrink(crash);
    CHECK(near(enemy.min.x, 0.2f, 1e-5f) && near(enemy.max.x, 1.8f, 1e-5f));
    nw_hazards_restore();
    CHECK(enemy.min.x == 0.0f && enemy.max.x == 2.0f);
    on.movement.crash.hazard_enemy = 50;
    on.movement.crash.hazard_fire = 25;
    crash_at(50, &on);
    nw_hazards_shrink(crash);
    CHECK(enemy.RADIUS == 0.25f && nw_hazards_particle(0.2f) == 0.05f);
    nw_hazards_restore();
    crash_at(50, &retail);
    nw_hazards_shrink(crash);
    CHECK(enemy.RADIUS == 0.5f && nw_hazards_particle(0.225f) == 0.225f);
    nw_hazards_restore();
    pObj[0] = pObj[1] = NULL;
    GAMEOBJECTCOUNT = 0;
}

static void spin_fruit(void)
{
    NwProfile retail = { 0 }, on = ONLY(spin_fruit), coco = COCO_ONLY(spin_fruit);
    struct obj_s *obj = &Character[0].obj;
    struct wumpa_s fruit = Wumpa[0];
    const struct {
        void (*at)(int, const NwProfile *);
        const NwProfile *p;
        s32 slide;
        float dx;
        u8 active;
        s32 control;
        short vehicle;
    } runs[] = {
        { crash_at, &on, 0, 0.6f, 0, 0, -1 },    { crash_at, &on, 0, 0.8f, 2, 0, -1 },
        { crash_at, &retail, 0, 0.6f, 3, 0, -1 }, { coco_at, &on, 0, 0.6f, 3, 0, -1 },
        { coco_at, &coco, 0, 0.6f, 0, 0, -1 },    { coco_at, &coco, 1, 0.9f, 0, 0, -1 },
        { crash_at, &on, 1, 0.9f, 2, 0, -1 },     { crash_at, &on, 0, 0.6f, 0, 1, 0x3B },
        { crash_at, &retail, 0, 0.6f, 3, 1, 0x3B }, { crash_at, &on, 0, 0.6f, 0, 2, -1 },
        { crash_at, &retail, 0, 0.6f, 3, 2, -1 },
    };
    TimeTrial = 0;
    for (size_t i = 0; i < sizeof(runs) / sizeof(runs[0]); i++) {
        runs[i].at(50, runs[i].p);
        VEHICLECONTROL = runs[i].control;
        Character[0].obj.vehicle = runs[i].vehicle;
        Character[0].slide = (short)runs[i].slide;
        obj->parent = &Character[0];
        obj->radius = 0.25f;
        obj->SCALE = 1.0f;
        obj->bot = -1.0f;
        obj->top = 1.0f;
        obj->attack = 2;
        Wumpa[0].pos = (struct nuvec_s){ runs[i].dx, 0.0f, 0.0f };
        Wumpa[0].active = 2;
        WumpaCollisions(obj);
        CHECK(Wumpa[0].active == runs[i].active && obj->attack == 2 && obj->radius == 0.25f);
    }
    VEHICLECONTROL = 0;
    Character[0].obj.vehicle = -1;
    Wumpa[0] = fruit;
}

static void time_trial(void)
{
    static struct ldata_s level;
    static MaskInfo mask;
    struct ldata_s *was = LDATA;
    struct creature_s *who = player;
    struct obj_s clock = { .character = 0x76 }, crate = { .character = 0x75 };
    NwProfile retail = { 0 }, masks = TT_ONLY(no_masks), shots = TT_ONLY(no_fruit_clock);

    LDATA = &level;
    player = &Character[0];
    crash_at(50, &masks);
    Character[0].obj.mask = &mask;
    mask.active = 2;
    nw_time_trial_started();
    CHECK(mask.active == 0);
    mask.active = 0x228;
    nw_time_trial_started();
    CHECK(mask.active == 0);
    level.flags = 0x200;
    mask.active = 2;
    nw_time_trial_started();
    CHECK(mask.active == 2);
    level.flags = 0;
    crash_at(50, &retail);
    Character[0].obj.mask = &mask;
    nw_time_trial_started();
    CHECK(mask.active == 2);
    CHECK(!nw_time_trial_skip_pickup(&clock));

    crash_at(50, &shots);
    CHECK(!nw_time_trial_skip_pickup(&clock));
    nw_time_trial_fruit(true);
    CHECK(nw_time_trial_skip_pickup(&clock) && !nw_time_trial_skip_pickup(&crate));
    nw_time_trial_fruit(false);
    crash_at(50, &masks);
    nw_time_trial_fruit(true);
    CHECK(!nw_time_trial_skip_pickup(&clock));
    nw_time_trial_fruit(false);
    LDATA = was;
    player = who;
}

static void mech_at(int hz, const NwProfile *p)
{
    crash_at(hz, p);
    VEHICLECONTROL = 1;
    vtog_time = vtog_duration = 1.0f;
    MechMoveInfo.WALKSPEED = 0.018f;
    GameTimer.frame = 1000;
    fadeval = 0;
    GameCam[0].yrot = 0;
    Character[0].obj.vehicle = 0x44;
    Character[0].obj.RADIUS = 0.35f;
    Character[0].obj.attack = 0x400;
    pad = (struct nupad_s){ 0 };
}

static void mech_stand_jump(void)
{
    NwProfile retail = { 0 }, on = MECH_ONLY(stand_jump);
    struct creature_s *c = &Character[0];
    mech_at(50, &on);
    c->obj.ground = 1;
    pad.paddata = 0x40;
    nw_mech_before(c, &pad);
    CHECK(c->obj.pad_speed == MechMoveInfo.WALKSPEED);
    nw_mech_after(c, &pad);
    CHECK(c->obj.pad_speed == 0.0f);
    c->obj.pad_speed = MechMoveInfo.RUNSPEED;
    nw_mech_before(c, &pad);
    CHECK(c->obj.pad_speed == MechMoveInfo.RUNSPEED);
    nw_mech_after(c, &pad);
    c->obj.pad_speed = 0.0f;
    c->target = 1;
    nw_mech_before(c, &pad);
    CHECK(c->obj.pad_speed == 0.0f);
    c->target = 0;
    GameTimer.frame = 10; /* no stick at the level's start */
    nw_mech_before(c, &pad);
    CHECK(c->obj.pad_speed == 0.0f);
    mech_at(50, &retail);
    c->obj.ground = 1;
    pad.paddata = 0x40;
    nw_mech_before(c, &pad);
    CHECK(c->obj.pad_speed == 0.0f);
    mech_at(50, &on);
    VEHICLECONTROL = 0;
    c->obj.ground = 1;
    pad.paddata = 0x40;
    nw_mech_before(c, &pad);
    CHECK(c->obj.pad_speed == 0.0f);
}

static void mech_shot(void)
{
    NwProfile retail = { 0 }, on = MECH_ONLY(shot_stop);
    struct creature_s *c = &Character[0];
    mech_at(50, &on);
    c->target = 2;
    c->tap = 7;
    nw_mech_before(c, &pad);
    CHECK(c->tap == 0);
    mech_at(50, &retail);
    c->target = 2;
    c->tap = 7;
    nw_mech_before(c, &pad);
    CHECK(c->tap == 7);
    on.movement.mech.shot_tap = false;
    mech_at(50, &on);
    c->target = 2;
    c->tap = 7;
    nw_mech_before(c, &pad);
    CHECK(c->tap == 7);

    NwProfile stop = { .movement = NW_MOVEMENT_NHANCED };
    stop.movement.mech.shot_stop_ms = 150;
    for (int hz = 50; hz <= 60; hz += 10) {
        mech_at(hz, &stop);
        int frames = 150 * hz / 1000;
        c->target = 2;
        nw_mech_before(c, &pad);
        c->fire = 30;
        c->tap = 35;
        nw_mech_after(c, &pad);
        c->target = 0;
        for (int frame = 1; frame <= frames; frame++) {
            GameTimer.frame++;
            c->obj.pad_speed = frame == frames ? MechMoveInfo.RUNSPEED : 0.0f;
            nw_mech_before(c, &pad);
            nw_mech_after(c, &pad);
            CHECK(frame == frames ? c->fire == 0 && c->tap == 0 : c->fire == 30);
        }
    }
    mech_at(50, &retail);
    c->target = 2;
    nw_mech_before(c, &pad);
    c->fire = 30;
    c->tap = 35;
    nw_mech_after(c, &pad);
    c->target = 0;
    GameTimer.frame += 100;
    c->obj.pad_speed = MechMoveInfo.RUNSPEED;
    nw_mech_after(c, &pad);
    CHECK(c->fire == 30 && c->tap == 35);
}

static void mech_aim_walk(void)
{
    NwProfile retail = { 0 }, on = MECH_ONLY(aim_walk);
    static struct nupad_s copy;
    struct creature_s *c = &Character[0];
    float friction = 0.0072f;
    mech_at(50, &on);
    pad.rdata.l_alg_x = 255;
    pad.rdata.l_alg_y = 127;
    pad.rdata.r_alg_x = 0;
    pad.rdata.r_alg_y = 200;
    CHECK(nw_mech_pad(c, &pad, &copy) == &pad);
    c->target = 1;
    CHECK(nw_mech_pad(c, &pad, &copy) == &copy && copy.rdata.l_alg_x == 0 && copy.rdata.l_alg_y == 200);
    CHECK(pad.rdata.l_alg_x == 255 && pad.rdata.r_alg_x == 0);
    in_speed = 0.0f;
    in_f_friction = in_s_friction = friction;
    MoveLoopXZ(&c->obj, &c->obj.thdg);
    CHECK(near(c->obj.mom.x, friction, 1e-4f) && fabsf(c->obj.mom.z) < 1e-4f && c->obj.hdg == 0);
    CHECK(in_speed == 0.0f && in_f_friction == friction);
    for (int i = 0; i < 20; i++) {
        MoveLoopXZ(&c->obj, &c->obj.thdg);
    }
    CHECK(near(c->obj.mom.x, MechMoveInfo.WALKSPEED * 1.5f, 1e-4f));
    mech_at(50, &on);
    c->target = 1;
    GameCam[0].yrot = 0x4000;
    pad.rdata.l_alg_x = 255;
    pad.rdata.l_alg_y = 127;
    nw_mech_pad(c, &pad, &copy);
    in_speed = 0.0f;
    in_f_friction = in_s_friction = friction;
    MoveLoopXZ(&c->obj, &c->obj.thdg);
    CHECK(fabsf(c->obj.mom.x) < 1e-4f && near(fabsf(c->obj.mom.z), friction, 1e-4f));
    mech_at(50, &on);
    c->target = 1;
    pad.rdata.l_alg_x = 150;
    pad.rdata.l_alg_y = 127;
    nw_mech_pad(c, &pad, &copy);
    in_speed = 0.0f;
    MoveLoopXZ(&c->obj, &c->obj.thdg);
    CHECK(c->obj.mom.x == 0.0f && c->obj.mom.z == 0.0f);
    mech_at(50, &retail);
    c->target = 1;
    CHECK(nw_mech_pad(c, &pad, &copy) == &pad);
}

static struct nuvec_s aim_dir(const struct creature_s *c)
{
    static struct nuvec_s ahead = { 0.0f, 0.0f, 1.0f };
    struct nuvec_s d;
    NuVecRotateX(&d, &ahead, -(u16)c->obj.target_xrot & 0xFFFF);
    NuVecRotateY(&d, &d, c->obj.hdg + (u16)c->obj.target_yrot);
    return d;
}

static void mech_aim(void)
{
    NwProfile retail = { 0 }, fast = MECH_ONLY(aim_fast), assist = MECH_ONLY(aim_assist);
    struct creature_s *c = &Character[0];
    fast.movement.mech.aim_speed = 200;
    mech_at(50, &fast);
    c->target = 1;
    c->obj.pad_speed = MechMoveInfo.RUNSPEED;
    c->obj.pad_dx = 1.0f;
    nw_mech_aim(c);
    CHECK(abs(c->obj.target_yrot - (int)(10923 * 1.0f / 32.0f)) <= 1 && c->obj.target_xrot == 0);
    c->fire = 1;
    c->obj.target_yrot = 0;
    nw_mech_aim(c);
    CHECK(c->obj.target_yrot == 0);
    mech_at(50, &retail);
    c->target = 1;
    c->obj.pad_speed = MechMoveInfo.RUNSPEED;
    c->obj.pad_dx = 1.0f;
    nw_mech_aim(c);
    CHECK(c->obj.target_yrot == 0);

    static struct obj_s enemy;
    enemy = (struct obj_s){ .pos = { 1.0f, 2.5f, 10.0f }, .vulnerable = 0x100, .SCALE = 1.0f };
    pObj[0] = &enemy;
    GAMEOBJECTCOUNT = 1;
    plr_target_firepos = (struct nuvec_s){ 0.0f, 1.0f, 0.0f };
    struct nuvec_s to = { 1.0f, 1.5f, 10.0f };
    float len = sqrtf(to.x * to.x + to.y * to.y + to.z * to.z);
    for (int h = 0; h < 2; h++) {
        mech_at(50, &assist);
        nw_mech_aim(c); /* not aiming: the next frame has no muzzle yet */
        c->target = 1;
        c->obj.hdg = h ? 0x1000 : 0;
        c->obj.target_yrot = h ? -0x1000 : 0;
        nw_mech_aim(c);
        CHECK(c->obj.target_xrot == 0 && c->obj.target_yrot == (h ? -0x1000 : 0));
        for (int i = 0; i < 300; i++) {
            nw_mech_aim(c);
        }
        struct nuvec_s d = aim_dir(c);
        CHECK((d.x * to.x + d.y * to.y + d.z * to.z) / len > 0.999f);
        CHECK(c->obj.target_xrot > 0);
    }
    enemy.pos = (struct nuvec_s){ 10.0f, 1.0f, 0.0f };
    mech_at(50, &assist);
    c->target = 1;
    nw_mech_aim(c);
    nw_mech_aim(c);
    CHECK(c->obj.target_yrot == 0);
    enemy.pos = (struct nuvec_s){ 0.0f, 1.0f, 25.0f };
    nw_mech_aim(c);
    CHECK(c->obj.target_yrot == 0 && c->obj.target_xrot == 0);
    enemy.pos = (struct nuvec_s){ 2.0f, 1.0f, 10.0f };
    enemy.vulnerable = 0x20;
    nw_mech_aim(c);
    CHECK(c->obj.target_yrot == 0);
    enemy.vulnerable = 0x100;
    enemy.dead = 1;
    nw_mech_aim(c);
    CHECK(c->obj.target_yrot == 0);
    enemy.dead = 0;
    nw_mech_aim(c);
    CHECK(c->obj.target_yrot > 0);
    enemy.pos = (struct nuvec_s){ 9.397f, 1.0f, 3.42f }; /* 70 degrees */
    c->obj.target_yrot = 0x2800;
    for (int i = 0; i < 300; i++) {
        nw_mech_aim(c);
    }
    CHECK(c->obj.target_yrot <= 0x2AAB && c->obj.target_yrot > 0x2A00);
    pObj[0] = NULL;
    GAMEOBJECTCOUNT = 0;
}

static void mech_hitbox(void)
{
    NwProfile retail = { 0 }, on = MECH_ONLY(hitbox), crash = ONLY(hazard_hitboxes);
    static struct obj_s enemy;
    struct obj_s *mech = &Character[0].obj;
    enemy = (struct obj_s){ .attack = 1, .vulnerable = 2, .RADIUS = 0.5f, .SCALE = 1.0f,
                            .min = { -1.0f, 0.0f, -1.0f }, .max = { 1.0f, 1.0f, 1.0f } };
    pObj[0] = &enemy;
    GAMEOBJECTCOUNT = 1;
    float cut = 0.35f * 0.3f;
    mech_at(50, &on);
    nw_hazards_shrink(mech);
    CHECK(near(enemy.RADIUS, 0.5f - cut, 1e-5f) && near(enemy.max.x, 1.0f - cut, 1e-5f));
    CHECK(near(enemy.min.z, -1.0f + cut, 1e-5f) && enemy.max.y == 1.0f && mech->RADIUS == 0.35f);
    nw_hazards_restore();
    CHECK(enemy.RADIUS == 0.5f && enemy.max.x == 1.0f && enemy.min.z == -1.0f);
    enemy.vulnerable = 0x400; /* the mech's own attack breaks it */
    nw_hazards_shrink(mech);
    CHECK(enemy.RADIUS == 0.5f);
    nw_hazards_restore();
    enemy.vulnerable = 2;
    CHECK(near(nw_hazards_chase(mech), 0.35f, 1e-6f) && near(mech->RADIUS, 0.35f * 0.7f, 1e-5f));
    mech->RADIUS = 0.35f;
    CHECK(near(nw_hazards_radius(mech), 0.35f * 0.7f, 1e-5f));
    mech_at(50, &crash);
    nw_hazards_shrink(mech);
    CHECK(enemy.RADIUS == 0.5f && nw_hazards_chase(mech) == 0.35f && mech->RADIUS == 0.35f);
    nw_hazards_restore();
    crash_at(50, &on);
    nw_hazards_shrink(&Character[0].obj);
    CHECK(enemy.RADIUS == 0.5f);
    nw_hazards_restore();
    mech_at(50, &retail);
    nw_hazards_shrink(mech);
    CHECK(enemy.RADIUS == 0.5f && nw_hazards_chase(mech) == 0.35f && nw_hazards_radius(mech) == 0.35f);
    nw_hazards_restore();
    pObj[0] = NULL;
    GAMEOBJECTCOUNT = 0;
}

static void sub_at(int hz, const NwProfile *p)
{
    nw_hz_set(hz);
    nw_profile_apply(&(NwProfile){ 0 });
    SubmarineMoveInfo.WALKSPEED = NW_HZ(0.024999999f, 0.020833334f);
    SubmarineMoveInfo.RUNSPEED = NW_HZ(0.06f, 0.050000004f);
    nw_profile_apply(p);
    memset(&Character[0], 0, sizeof(Character[0]));
    VEHICLECONTROL = 1;
    vtog_blend = 0;
    Character[0].obj.vehicle = 0x20;
}

/* angle as MovePlayer gives it: 0 up, 0x4000 right. */
static void sub_stick(float dx, u16 angle)
{
    Character[0].obj.pad_speed = SubmarineMoveInfo.RUNSPEED;
    Character[0].obj.pad_dx = dx;
    Character[0].obj.pad_angle = angle;
}

/* A frame of MovePlayer's heading, with a turn of retail's the hook throws away. */
static void sub_frame(void)
{
    GameTimer.frame++;
    nw_sub_move(&Character[0]);
    Character[0].obj.hdg += 0x1234;
    nw_sub_turn(&Character[0]);
}

static int sub_turn_to(u16 hdg)
{
    int frames = 0;
    while (Character[0].obj.hdg != hdg && frames < 100) {
        sub_frame();
        frames++;
    }
    return frames;
}

static void sub_turning(void)
{
    NwProfile on = SUB_ONLY(turning), retail = { .movement = NW_MOVEMENT_RETAIL };
    struct obj_s *sub = &Character[0].obj;

    /* 0x369 a frame at 200 %. */
    sub_at(50, &on);
    sub_stick(-0.7f, 0xA000);
    int pal = sub_turn_to(0x8000);
    CHECK(pal == 19 && sub->thdg == 0x8000);
    sub_at(60, &on);
    sub_stick(-0.7f, 0xA000);
    int ntsc = sub_turn_to(0x8000);
    CHECK(fabsf(pal / 50.0f - ntsc / 60.0f) <= 1.0f / 50.0f);
    sub_at(50, &on);
    sub_stick(-0.7f, 0xA000);
    for (int i = 0; i < 5; i++) {
        sub_frame();
    }
    CHECK(sub->hdg == 5 * 0x6D2);
    sub_stick(0.7f, 0x6000);
    sub_frame();
    CHECK(sub->hdg == 4 * 0x6D2 && sub->thdg == 0);
    sub_stick(-0.7f, 0xA000);
    sub_frame();
    sub->pad_speed = 0.0f;
    CHECK(sub_turn_to(0x8000) == 14);
    sub_stick(0.0f, 0);
    sub_frame();
    CHECK(sub->hdg == 0x8000);
    GameTimer.frame += 10;
    sub->hdg = 0x4000;
    sub_frame();
    CHECK(sub->hdg == 0x4000);
    on.movement.submarine.turn_speed = 400;
    sub_at(50, &on);
    sub_stick(-0.7f, 0xA000);
    sub_frame();
    CHECK(sub->hdg == 4 * 0x369);
    vtog_blend = 1;
    sub_frame();
    CHECK(sub->hdg == 4 * 0x369 + 0x1234);
    vtog_blend = 0;
    VEHICLECONTROL = 0;
    sub_frame();
    CHECK(sub->hdg == 4 * 0x369 + 2 * 0x1234);
    sub_at(50, &retail);
    sub_stick(-0.7f, 0xA000);
    sub_frame();
    CHECK(sub->hdg == 0x1234);
}

/* Frames from level until the nose is 3/4 of the way up. */
static int sub_climb(void)
{
    struct obj_s *sub = &Character[0].obj;
    int frames = 0;
    sub->xrot = 0;
    sub_stick(0.0f, 0);
    while ((s16)sub->xrot < 0x3000 && frames < 1000) {
        nw_sub_pitch_before(sub);
        sub->xrot += 0x10;
        nw_sub_pitch(sub, 2);
        frames++;
    }
    return frames;
}

static void sub_pitch(void)
{
    NwProfile on = SUB_ONLY(turning), retail = { .movement = NW_MOVEMENT_RETAIL };
    struct obj_s *sub = &Character[0].obj;

    /* At 100 % retail's PAL seek, a 32nd of the way; 200 % as fast in seconds at both rates. */
    on.movement.submarine.pitch_speed = 100;
    sub_at(50, &on);
    sub_stick(0.0f, 0);
    nw_sub_pitch_before(sub);
    nw_sub_pitch(sub, 2);
    CHECK(sub->xrot == 0x200);
    on.movement.submarine.pitch_speed = 200;
    sub_at(50, &on);
    int pal = sub_climb();
    sub_at(60, &on);
    int ntsc = sub_climb();
    CHECK(pal >= 21 && pal <= 23 && fabsf(pal / 50.0f - ntsc / 60.0f) <= 1.0f / 50.0f);
    sub->pad_speed = 0.0f;
    nw_sub_pitch_before(sub);
    nw_sub_pitch(sub, 2);
    CHECK((s16)sub->xrot < 0x3000);
    sub_at(50, &on);
    sub_stick(0.0f, 0);
    nw_sub_pitch_before(sub);
    sub->xrot = 0x10;
    nw_sub_pitch(sub, 1);
    CHECK(sub->xrot == 0x10);
    sub->flags = 0x10000;
    nw_sub_pitch(sub, 2);
    CHECK(sub->xrot == 0x10);
    sub_at(50, &retail);
    sub_stick(0.0f, 0);
    nw_sub_pitch_before(sub);
    sub->xrot = 0x10;
    nw_sub_pitch(sub, 2);
    CHECK(sub->xrot == 0x10);
}

static int sub_frames(bool stop)
{
    struct obj_s *sub = &Character[0].obj;
    float step = NW_HZ(0.00144f, 0.001f);
    int frames = 0;
    sub_stick(1.0f, 0x4000);
    float top = sub->pad_speed;
    sub->xrot = 0;
    sub->mom = (struct nuvec_s){ 0.0f, 0.0f, stop ? top : 0.0f };
    if (stop) {
        sub->pad_speed = 0.0f;
    }
    while ((stop ? sub->mom.z > 0.0f : sub->mom.z < top) && frames < 1000) {
        sub->mom.z = stop ? fmaxf(sub->mom.z - step, 0.0f) : fminf(sub->mom.z + step, top);
        nw_sub_accel(&sub->mom);
        frames++;
    }
    return frames;
}

static void sub_speed(void)
{
    NwProfile on = SUB_ONLY(speed), retail = { .movement = NW_MOVEMENT_RETAIL };
    struct obj_s *sub = &Character[0].obj;
    on.movement.submarine.speed_top = 125;
    on.movement.submarine.speed_accel = 200;

    /* Retail: 0.06 a frame, 0.00144 a frame more each frame. */
    sub_at(50, &retail);
    CHECK(SubmarineMoveInfo.RUNSPEED == 0.06f && sub_frames(false) == 42 && sub_frames(true) == 42);
    sub_at(50, &on);
    CHECK(near(SubmarineMoveInfo.RUNSPEED, 0.075f, 1e-6f) && near(SubmarineMoveInfo.WALKSPEED, 0.03125f, 1e-6f));
    int pal = sub_frames(false);
    CHECK(pal == 27 && sub_frames(true) == 27);
    sub_at(60, &on);
    CHECK(near(SubmarineMoveInfo.RUNSPEED, 0.0625f, 1e-6f));
    CHECK(fabsf(pal / 50.0f - sub_frames(false) / 60.0f) <= 1.0f / 50.0f);
    sub_at(50, &on);
    sub_stick(0.0f, 0);
    sub->xrot = 0x4000;
    struct nuvec_s want;
    NuVecRotateX(&want, &v001, -sub->xrot);
    nw_sub_accel(&sub->mom);
    CHECK(near(fabsf(sub->mom.y), 0.00144f, 1e-4f) && (sub->mom.y > 0.0f) == (want.y > 0.0f) && sub->mom.z == 0.0f);
    struct nuvec_s other = { 0.0f, 0.0f, 0.0f };
    nw_sub_accel(&other);
    CHECK(other.y == 0.0f && other.z == 0.0f);
    sub_stick(1.0f, 0x4000);
    sub->xrot = 0;
    sub->mom = (struct nuvec_s){ 0.0f, 0.0f, 0.0f };
    sub->dead = 1;
    nw_sub_accel(&sub->mom);
    CHECK(sub->mom.z == 0.0f);
    on.movement.submarine.speed_top = 200;
    nw_profile_request(&on);
    nw_gameplay_swap();
    CHECK(near(SubmarineMoveInfo.RUNSPEED, 0.12f, 1e-6f));
    nw_profile_request(&retail);
    nw_gameplay_swap();
    CHECK(SubmarineMoveInfo.RUNSPEED == 0.06f && SubmarineMoveInfo.WALKSPEED == 0.024999999f);
    SubmarineMoveInfo.RUNSPEED = 0.5f;
    nw_profile_apply(&on);
    CHECK(SubmarineMoveInfo.RUNSPEED == 0.5f && SubmarineMoveInfo.WALKSPEED != 0.024999999f);
    sub_at(50, &retail);
}

static void sub_hitbox(void)
{
    NwProfile on = SUB_ONLY(hitbox), retail = { .movement = NW_MOVEMENT_RETAIL };
    struct obj_s *sub = &Character[0].obj;
    on.movement.submarine.hitbox_size = 75;

    struct CharacterData *d = &CData[0x20];
    float min = d->min.y, max = d->max.y;
    sub_at(50, &on);
    sub->RADIUS = 0.7f;
    sub->SCALE = 1.0f;
    sub->pos.y = 1.6f;
    sub->bot = -0.6f;
    sub->top = 0.5f;
    sub->objbot = 1.0f;
    sub->objtop = 2.1f;
    nw_sub_shrink();
    CHECK(near(sub->RADIUS, 0.525f, 1e-6f) && near(sub->objbot, 1.1375f, 1e-6f) && near(sub->objtop, 1.9625f, 1e-6f));
    CHECK(near(sub->bot, -0.4625f, 1e-6f) && near(sub->top, 0.3625f, 1e-6f));
    CHECK(near(d->min.y, min + (max - min) * 0.125f, 1e-6f) && near(d->max.y, max - (max - min) * 0.125f, 1e-6f));
    nw_sub_shrink();
    nw_sub_restore();
    CHECK(near(sub->RADIUS, 0.525f, 1e-6f));
    nw_sub_restore();
    CHECK(sub->RADIUS == 0.7f && near(sub->objbot, 1.0f, 1e-6f) && near(sub->objtop, 2.1f, 1e-6f));
    CHECK(sub->bot == -0.6f && sub->top == 0.5f && d->min.y == min && d->max.y == max);
    CHECK(near(nw_sub_particle(0.2f), 0.15f, 1e-6f));
    nw_sub_shrink();
    sub->pos.y = 2.0f;
    sub->bot = d->min.y;
    sub->top = d->max.y;
    sub->objbot = sub->pos.y + sub->bot;
    sub->objtop = sub->pos.y + sub->top;
    CHECK(near(sub->objtop - sub->objbot, (max - min) * 0.75f, 1e-5f));
    nw_sub_restore();
    CHECK(near(sub->objbot, 2.0f + min, 1e-5f) && near(sub->objtop, 2.0f + max, 1e-5f) && d->min.y == min);
    VEHICLECONTROL = 0;
    nw_sub_shrink();
    CHECK(sub->RADIUS == 0.7f && nw_sub_particle(0.2f) == 0.2f);
    nw_sub_restore();
    sub_at(50, &retail);
    sub->RADIUS = 0.7f;
    nw_sub_shrink();
    CHECK(sub->RADIUS == 0.7f && nw_sub_particle(0.2f) == 0.2f);
    nw_sub_restore();
}

static void sub_weapons(void)
{
    NwProfile on = SUB_ONLY(weapons), retail = { .movement = NW_MOVEMENT_RETAIL };
    struct creature_s *plr = &Character[0];
    struct nuvec_s torpedo = { 0.0f, 0.0f, 0.16f }, bomb, v;

    on.movement.submarine.torpedo_rate = 200;
    on.movement.submarine.bomb_rate = 400;
    sub_at(50, &on);
    nw_sub_fire_before(plr);
    plr->fire = 0x19;
    plr->tap = 0x32;
    nw_sub_fire_after(plr);
    CHECK(plr->fire == 13 && plr->tap == 13);
    plr->fire = 5;
    nw_sub_fire_before(plr);
    nw_sub_fire_after(plr);
    CHECK(plr->fire == 5);
    sub_at(60, &on);
    nw_sub_fire_before(plr);
    plr->fire = 0x1E;
    nw_sub_fire_after(plr);
    CHECK(plr->fire == 15);
    on.movement.submarine.torpedo_speed = 200;
    on.movement.submarine.bomb_speed = 200;
    sub_at(50, &on);
    plr->obj.mom.y = 0.01f;
    bomb = (struct nuvec_s){ 0.0f, 0.01f - 0.02f, 0.0f };
    nw_sub_fire_before(plr);
    CHECK(nw_sub_launch(4, &torpedo, &plr->obj, &v) == &v && near(v.z, 0.32f, 1e-6f) && torpedo.z == 0.16f);
    CHECK(nw_sub_launch(10, &bomb, &plr->obj, &v) == &v && near(v.y, -0.03f, 1e-5f));
    CHECK(nw_sub_launch(4, &torpedo, &Character[1].obj, &v) == &torpedo);
    CHECK(nw_sub_launch(2, &torpedo, &plr->obj, &v) == &torpedo);
    nw_sub_fire_after(plr);
    CHECK(nw_sub_launch(4, &torpedo, &plr->obj, &v) == &torpedo);
    /* The bomb sinks toward SPRINTSPEED, which is terminal_fall_speed. */
    CHECK((void *)D_005F28F8 == (void *)&SubmarineMoveInfo.SPRINTSPEED);
    SubmarineMoveInfo.SPRINTSPEED = 0.08f;
    sub_at(50, &(NwProfile){ 0 });
    SubmarineMoveInfo.SPRINTSPEED = 0.08f;
    nw_profile_apply(&on);
    CHECK(near(SubmarineMoveInfo.SPRINTSPEED, 0.16f, 1e-6f));
    nw_profile_apply(&retail);
    CHECK(SubmarineMoveInfo.SPRINTSPEED == 0.08f);
    sub_at(50, &on);
    VEHICLECONTROL = 0;
    nw_sub_fire_before(plr);
    plr->fire = 0x19;
    nw_sub_fire_after(plr);
    CHECK(plr->fire == 0x19 && nw_sub_launch(4, &torpedo, &plr->obj, &v) == &torpedo);
    sub_at(50, &retail);
    nw_sub_fire_before(plr);
    plr->fire = 0x19;
    nw_sub_fire_after(plr);
    CHECK(plr->fire == 0x19);
}

/* No level loaded, so retail's burst (GDeb[130] -1) only clears the fruit. */
static void sub_fruit(void)
{
    NwProfile on = SUB_ONLY(pass_fruit), retail = { .movement = NW_MOVEMENT_RETAIL };
    struct obj_s shot = { .pos = { 1.0f, 2.0f, 3.0f }, .RADIUS = 0.1f, .SCALE = 0.6f, .bot = -0.1f, .top = 0.1f };
    struct wumpa_s fruit = Wumpa[0];

    CHECK(GDeb[130].i == -1);
    TimeTrial = 0;
    Wumpa[0].pos = shot.pos;
    sub_at(50, &on);
    Wumpa[0].active = 2;
    nw_sub_shots(true);
    CHECK(HitWumpa(&shot, 1) == 0 && Wumpa[0].active == 2);
    nw_sub_shots(false);
    CHECK(HitWumpa(&shot, 1) == 1 && Wumpa[0].active == 0);
    sub_at(50, &retail);
    Wumpa[0].active = 2;
    nw_sub_shots(true);
    CHECK(HitWumpa(&shot, 1) == 1 && Wumpa[0].active == 0);
    nw_sub_shots(false);
    Wumpa[0] = fruit;
}

static RailPosition jeep_rail;

/* Crash driving it on a rail at 0x4000. */
static void jeep_at(int hz, const NwProfile *p, int level)
{
    nw_hz_set(hz);
    nw_profile_apply(&(NwProfile){ 0 });
    SMOKEYSPEED = 8.0f;
    SMOKEYBOOSTSPEED = 12.0f;
    OFFROADERSEEK = 0.02f;
    OFFROADERSPEEDTIME = 2.0f;
    OffRoaderMoveInfo.RUNSPEED = NW_HZ(0.12f, 0.10000001f);
    OffRoaderMoveInfo.SPRINTSPEED = NW_HZ(0.17999999f, 0.15f);
    nw_profile_apply(p);
    memset(&Character[0], 0, sizeof(Character[0]));
    Character[0].obj.vehicle = 0x99;
    VEHICLECONTROL = 1;
    Level = level;
    vtog_blend = 0;
    jeep_rail = (RailPosition){ .angle = 0x4000, .mode = 1 };
    best_cRPos = &jeep_rail;
}

static u16 jeep_turn(u16 hdg, s32 off, s32 shift)
{
    Character[0].obj.hdg = hdg;
    Character[0].obj.thdg = (u16)(jeep_rail.angle + off);
    return SeekRot(hdg, Character[0].obj.thdg, shift);
}

static bool jeep_turn_retail(u16 hdg, s32 off, s32 shift)
{
    u16 target = (u16)(jeep_rail.angle + off);
    return jeep_turn(hdg, off, shift) == SeekRot__retail(hdg, target, shift) && Character[0].obj.thdg == target;
}

static void jeep_steer(void)
{
    NwProfile retail = { 0 }, on = JEEP_ONLY(steering);
    static const s32 offs[] = { 0x2AAB, -0x2AAB, 0x1000, -0x1000, 0x123, -1, 0 };
    static const u16 hdgs[] = { 0x4000, 0x3000, 0x5555, 0xFFF0, 0x0010 };
    jeep_at(50, &retail, 3);
    CHECK(jeep_turn(0x4000, 0x2000, 5) == 0x4100 && Character[0].obj.thdg == 0x6000);
    for (size_t h = 0; h < sizeof(hdgs) / sizeof(hdgs[0]); h++) {
        for (size_t o = 0; o < sizeof(offs) / sizeof(offs[0]); o++) {
            jeep_at(50, &retail, 3);
            CHECK(jeep_turn_retail(hdgs[h], offs[o], 5));
            jeep_at(60, &retail, 8);
            CHECK(jeep_turn_retail(hdgs[h], offs[o], 3));
        }
    }
    on.movement.jeep.steer_response = on.movement.jeep.steer_angle = 100;
    for (size_t h = 0; h < sizeof(hdgs) / sizeof(hdgs[0]); h++) {
        for (size_t o = 0; o < sizeof(offs) / sizeof(offs[0]); o++) {
            jeep_at(50, &on, 3);
            CHECK(jeep_turn_retail(hdgs[h], offs[o], 5));
            jeep_at(50, &on, 8);
            CHECK(jeep_turn_retail(hdgs[h], offs[o], 3));
        }
    }
    on = JEEP_ONLY(steering);
    on.movement.jeep.steer_response = 200;
    on.movement.jeep.steer_angle = 100;
    jeep_at(50, &on, 8);
    CHECK(abs((s16)(jeep_turn(0x4000, 0x1000, 3) - (0x4000 + 960))) <= 1); /* 0x1000 * (1 - (7/8)^2) */
    jeep_at(50, &on, 3);
    CHECK(abs((s16)(jeep_turn(0x4000, 0x2000, 5) - (0x4000 + 504))) <= 1); /* 0x2000 * (1 - (31/32)^2) */
    CHECK(abs((s16)(jeep_turn(0x4000, -0x2000, 5) - (0x4000 - 504))) <= 1);
    on.movement.jeep.steer_response = 100;
    jeep_at(60, &on, 8);
    u16 hdg = 0x4000 + 0x1000;
    for (int i = 0; i < 60; i++) {
        hdg = jeep_turn(hdg, 0, 3);
    }
    float left = (float)(hdg - 0x4000) / 0x1000;
    CHECK(fabsf(left - powf(7.0f / 8.0f, 50.0f)) < 0.01f);
    on.movement.jeep.steer_angle = 50;
    jeep_at(50, &on, 8);
    jeep_turn(0x4000, 0x1000, 3);
    CHECK(Character[0].obj.thdg == 0x4800);
    jeep_turn(0x4000, -0x1000, 3);
    CHECK(Character[0].obj.thdg == 0x3800);
    on.movement.jeep.steer_angle = 150;
    jeep_at(50, &on, 3);
    jeep_turn(0x4000, 0x2AAB, 5);
    CHECK(Character[0].obj.thdg == 0x4000 + 0x3FFF);
    jeep_turn(0x4000, 0, 5);
    CHECK(Character[0].obj.thdg == 0x4000);
    jeep_at(50, &on, 8);
    CHECK(jeep_turn_retail(0x4000, 0x1000, 2) && jeep_turn_retail(0x4000, 0x1000, 5));
    Character[0].obj.hdg = 0x4000;
    Character[0].obj.thdg = 0x5000;
    CHECK(SeekRot(0x3000, 0x5000, 3) == SeekRot__retail(0x3000, 0x5000, 3) && Character[0].obj.thdg == 0x5000);
    CHECK(SeekRot(0x4000, 0x4800, 3) == SeekRot__retail(0x4000, 0x4800, 3) && Character[0].obj.thdg == 0x5000);
    vtog_blend = 1;
    CHECK(jeep_turn_retail(0x4000, 0x1000, 3));
    vtog_blend = 0;
    best_cRPos = NULL;
    CHECK(jeep_turn_retail(0x4000, 0x1000, 3));
    best_cRPos = &jeep_rail;
    VEHICLECONTROL = 0;
    CHECK(jeep_turn_retail(0x4000, 0x1000, 3));
    VEHICLECONTROL = 1;
    Character[0].obj.vehicle = -1;
    CHECK(jeep_turn_retail(0x4000, 0x1000, 3));
    best_cRPos = NULL;
    Level = 35;
}

static void jeep_speed(void)
{
    NwProfile retail = { 0 }, on = JEEP_ONLY(speed);
    on.movement.jeep.speed_top = 110;
    on.movement.jeep.speed_accel = 150;
    jeep_at(50, &on, 3);
    CHECK(SMOKEYSPEED == 8.0f * 1.5f && SMOKEYBOOSTSPEED == 12.0f * 1.5f);
    CHECK(OFFROADERSPEEDTIME == 2.0f * (1.1f / 1.5f));
    CHECK(near(SMOKEYSPEED * OFFROADERSPEEDTIME, 8.0f * 2.0f * 1.1f, 1e-6f));
    CHECK(near(SMOKEYBOOSTSPEED * OFFROADERSPEEDTIME, 12.0f * 2.0f * 1.1f, 1e-6f));
    CHECK(OffRoaderMoveInfo.RUNSPEED == 0.12f * 1.1f && OffRoaderMoveInfo.SPRINTSPEED == 0.17999999f * 1.1f);
    jeep_at(60, &on, 8);
    CHECK(OffRoaderMoveInfo.RUNSPEED == 0.10000001f * 1.1f && OffRoaderMoveInfo.SPRINTSPEED == 0.15f * 1.1f);
    CHECK(SMOKEYSPEED == 8.0f * 1.5f && OFFROADERSPEEDTIME == 2.0f * (1.1f / 1.5f));
    on.movement.jeep.speed_top = 150;
    on.movement.jeep.speed_accel = 100;
    nw_profile_apply(&on);
    CHECK(SMOKEYSPEED == 8.0f && OFFROADERSPEEDTIME == 2.0f * 1.5f && OffRoaderMoveInfo.RUNSPEED == 0.10000001f * 1.5f);
    jeep_at(50, &retail, 3);
    CHECK(SMOKEYSPEED == 8.0f && SMOKEYBOOSTSPEED == 12.0f && OFFROADERSPEEDTIME == 2.0f);
    CHECK(OffRoaderMoveInfo.RUNSPEED == 0.12f && OffRoaderMoveInfo.SPRINTSPEED == 0.17999999f);
    SMOKEYSPEED = 5.0f;
    OffRoaderMoveInfo.RUNSPEED = 0.2f;
    nw_profile_apply(&on);
    CHECK(SMOKEYSPEED == 5.0f && OffRoaderMoveInfo.RUNSPEED == 0.2f && OFFROADERSPEEDTIME == 2.0f * 1.5f);
    nw_profile_apply(&retail);
    CHECK(SMOKEYSPEED == 5.0f && OffRoaderMoveInfo.RUNSPEED == 0.2f && OFFROADERSPEEDTIME == 2.0f);
    jeep_at(50, &retail, 35);
}

static void jeep_grip(void)
{
    NwProfile retail = { 0 }, on = JEEP_ONLY(grip);
    on.movement.jeep.grip_speed = 300;
    jeep_at(50, &on, 3);
    CHECK(OFFROADERSEEK == 0.02f * 3.0f && SMOKEYSPEED == 8.0f && OffRoaderMoveInfo.RUNSPEED == 0.12f);
    on.movement.jeep.grip_speed = 1000;
    nw_profile_apply(&on);
    CHECK(OFFROADERSEEK == 0.02f * 10.0f);
    nw_profile_apply(&retail);
    CHECK(OFFROADERSEEK == 0.02f);
    OFFROADERSEEK = 0.05f;
    nw_profile_apply(&on);
    CHECK(OFFROADERSEEK == 0.05f);
    jeep_at(50, &retail, 35);
}

extern struct NEWBUGGY PlayerAtlas, EarthBoss;
extern s32 Level;
void ProcessMovementAtlas(struct NEWBUGGY *Atlas, f32 DeltaTime);

static s32 roll_ground = 2; /* the ball's onground as the step sees it, after ProcessAtlas's shift */

/* The stick at ang degrees (90 is +x) by mag. */
static struct NEWBUGGY roll(struct NEWBUGGY *b, const NwProfile *p, float vx, float ang, float mag, float dt)
{
    nw_profile_apply(p);
    memset(b, 0, sizeof(*b));
    b->type = b == &PlayerAtlas ? 1 : 2;
    b->ball_radius = 0.65f;
    b->onground = roll_ground;
    b->lastnormal = (struct nuvec_s){ 0.0f, 1.0f, 0.0f };
    b->ball_vel = (struct nuvec_s){ vx, 0.0f, 0.0f };
    b->inputang = ang;
    b->inputmag = mag;
    ProcessMovementAtlas(b, dt);
    return *b;
}

static bool as_retail(struct NEWBUGGY *b, const NwProfile *p, float vx, float ang, float mag, float dt)
{
    struct NEWBUGGY r = roll(b, &(NwProfile){ 0 }, vx, ang, mag, dt);
    struct NEWBUGGY t = roll(b, p, vx, ang, mag, dt);
    return memcmp(&r, &t, sizeof(r)) == 0;
}

/* The tests have no terrain: NewShadowMask finds no floor anywhere, a pit wherever the guard looks. */
static void atlasphere(void)
{
    NwProfile retail = { 0 }, all = { .movement = NW_MOVEMENT_NHANCED };
    NwProfile steer = ATLAS_ONLY(steer), brake = ATLAS_ONLY(brake), guard = ATLAS_ONLY(edge_guard);
    all.movement.atlasphere.edge_guard = true;
    steer.movement.atlasphere.steer_turn = brake.movement.atlasphere.brake_force = 200;
    for (int hz = 50; hz <= 60; hz += 10) {
        float dt = hz == 50 ? 0.02f : 0.016666668f;
        struct NEWBUGGY r, b;

        r = roll(&PlayerAtlas, &retail, 5.0f, 0.0f, 1.0f, dt);
        CHECK(r.ball_vel.z > 0.1f);
        b = roll(&PlayerAtlas, &steer, 5.0f, 0.0f, 1.0f, dt);
        CHECK(near(hypotf(b.ball_vel.x, b.ball_vel.z), hypotf(r.ball_vel.x, r.ball_vel.z), 1e-5f));
        CHECK(b.ball_vel.z > 1.95f * r.ball_vel.z && b.ball_vel.z < 2.0f * r.ball_vel.z);
        CHECK(near(b.ball_target.z, r.ball_target.z + 0.5f * dt * (b.ball_vel.z - r.ball_vel.z), 1e-4f));
        CHECK(b.ball_vel.y == r.ball_vel.y && b.ball_target.y == r.ball_target.y);
        steer.movement.atlasphere.steer_turn = 400;
        CHECK(roll(&PlayerAtlas, &steer, 5.0f, 0.0f, 1.0f, dt).ball_vel.z > 3.8f * r.ball_vel.z);
        steer.movement.atlasphere.steer_turn = 200;
        r = roll(&PlayerAtlas, &retail, 5.0f, 90.0f, 1.0f, dt);
        CHECK(near(roll(&PlayerAtlas, &steer, 5.0f, 90.0f, 1.0f, dt).ball_vel.x, r.ball_vel.x, 1e-6f));
        CHECK(as_retail(&PlayerAtlas, &steer, 5.0f, 0.0f, 0.0f, dt));

        r = roll(&PlayerAtlas, &retail, 5.0f, 270.0f, 1.0f, dt);
        CHECK(r.ball_force.x < -7.0f && r.ball_vel.x > 0.0f);
        b = roll(&PlayerAtlas, &brake, 5.0f, 270.0f, 1.0f, dt);
        CHECK(near(b.ball_vel.x, r.ball_vel.x + r.ball_force.x * dt, 1e-5f));
        CHECK(near(b.ball_target.x, r.ball_target.x + 0.5f * dt * dt * r.ball_force.x, 1e-6f));
        CHECK(b.ball_vel.y == r.ball_vel.y && b.ball_target.y == r.ball_target.y);
        brake.movement.atlasphere.brake_force = 400;
        b = roll(&PlayerAtlas, &brake, 5.0f, 270.0f, 1.0f, dt);
        CHECK(near(b.ball_vel.x, r.ball_vel.x + 3.0f * r.ball_force.x * dt, 1e-5f));
        b = roll(&PlayerAtlas, &brake, 0.2f, 270.0f, 1.0f, dt);
        CHECK(fabsf(b.ball_vel.x) < 1e-6f);
        brake.movement.atlasphere.brake_force = 200;
        CHECK(as_retail(&PlayerAtlas, &brake, 5.0f, 0.0f, 1.0f, dt));
        CHECK(as_retail(&PlayerAtlas, &brake, 5.0f, 90.0f, 1.0f, dt));
        CHECK(as_retail(&PlayerAtlas, &brake, 5.0f, 0.0f, 0.0f, dt));
        brake.movement.atlasphere.coast_brake = 50;
        r = roll(&PlayerAtlas, &retail, 5.0f, 0.0f, 0.0f, dt);
        b = roll(&PlayerAtlas, &brake, 5.0f, 0.0f, 0.0f, dt);
        CHECK(near(b.ball_vel.x, r.ball_vel.x - 0.5f * 7.9863551f * dt, 1e-5f) && b.ball_vel.z == r.ball_vel.z);
        s32 level = Level;
        Level = 0x15;
        r = roll(&PlayerAtlas, &retail, 5.0f, 0.0f, 0.0f, dt);
        b = roll(&PlayerAtlas, &brake, 5.0f, 0.0f, 0.0f, dt);
        CHECK(near(b.ball_vel.x, r.ball_vel.x - 0.5f * 9.998477f * dt, 1e-5f));
        Level = level;
        brake.movement.atlasphere.coast_brake = 0;

        r = roll(&PlayerAtlas, &retail, 3.0f, 0.0f, 0.0f, dt);
        b = roll(&PlayerAtlas, &guard, 3.0f, 0.0f, 0.0f, dt);
        CHECK(near(b.ball_vel.x, r.ball_vel.x * (1.0f - dt / 0.3f), 1e-5f));
        CHECK(near(b.ball_target.x, r.ball_target.x - 0.5f * dt * dt * r.ball_vel.x / 0.3f, 1e-6f));
        guard.movement.atlasphere.guard_brake = 100;
        b = roll(&PlayerAtlas, &guard, 3.0f, 0.0f, 0.0f, dt);
        CHECK(near(b.ball_vel.x, r.ball_vel.x - 7.9863551f * dt, 1e-5f));
        guard.movement.atlasphere.guard_brake = 300;
        b = roll(&PlayerAtlas, &guard, 0.2f, 0.0f, 0.0f, dt);
        CHECK(near(b.ball_vel.x, -0.05f, 1e-4f));
        CHECK(as_retail(&PlayerAtlas, &guard, 3.0f, 90.0f, 1.0f, dt));
        r = roll(&PlayerAtlas, &retail, 3.0f, 90.0f, 1.0f, dt);
        guard.movement.atlasphere.guard_push = false;
        CHECK(roll(&PlayerAtlas, &guard, 3.0f, 90.0f, 1.0f, dt).ball_vel.x < r.ball_vel.x);
        guard.movement.atlasphere.guard_push = true;
        r = roll(&PlayerAtlas, &retail, 3.0f, 90.0f, 0.4f, dt);
        CHECK(roll(&PlayerAtlas, &guard, 3.0f, 90.0f, 0.4f, dt).ball_vel.x < r.ball_vel.x);
        CHECK(as_retail(&PlayerAtlas, &guard, 8.0f, 0.0f, 0.0f, dt));

        CHECK(as_retail(&EarthBoss, &all, 3.0f, 270.0f, 1.0f, dt));
        CHECK(!as_retail(&PlayerAtlas, &all, 3.0f, 270.0f, 1.0f, dt));
        roll_ground = 0;
        CHECK(as_retail(&PlayerAtlas, &all, 3.0f, 270.0f, 1.0f, dt));
        CHECK(as_retail(&PlayerAtlas, &all, 3.0f, 0.0f, 0.0f, dt));
        roll_ground = 4; /* touched the step before last */
        CHECK(!as_retail(&PlayerAtlas, &all, 3.0f, 270.0f, 1.0f, dt));
        roll_ground = 2;
    }
    nw_profile_apply(&retail);
    memset(&PlayerAtlas, 0, sizeof(PlayerAtlas));
    memset(&EarthBoss, 0, sizeof(EarthBoss));
}

extern struct GLIDERSTRUCT PlayerGlider;
extern struct battleship_s BattleShipList[6];
extern struct gunboat_s GunBoatList[4];
extern struct zoffa_s EnemyZoffa[4];
extern struct gliderbomb_s GliderBombs[10];
extern struct creature_s *player;
extern f32 Level_TargetTime;
extern f32 TorpedoTime;
extern f32 FlyingLevelCompleteTimer;
extern f32 Level_GliderFloor;
extern f32 Level_GliderCeiling;
extern f32 Level_GliderCurrentCeiling;
extern f32 Level_GliderRadius;
extern f32 Level_GliderCentreX;
extern f32 Level_GliderCentreZ;
extern s32 FlyingLevelExtro;
extern s32 FireFlyIntroOn;
extern s32 WBIntroOn;
void ControlGlider(struct GLIDERSTRUCT *glider, struct nupad_s *pad);
void ControlGlider__retail(struct GLIDERSTRUCT *glider, struct nupad_s *pad);
void GliderFire(struct GLIDERSTRUCT *glider, struct nupad_s *pad);

static void firefly_at(int hz, const NwProfile *p, s32 level)
{
    nw_hz_set(hz);
    nw_profile_apply(p);
    Level = level;
    memset(&Character[0], 0, sizeof(Character[0]));
    Character[0].obj.vehicle = 0x8B;
    player = &Character[0];
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    PlayerGlider.Cre = &Character[0];
    PlayerGlider.Position = (struct nuvec_s){ 40.0f, 15.0f, 50.0f };
    PlayerGlider.AngleY = 30.0f;
    Level_GliderFloor = 3.0f;
    Level_GliderCeiling = Level_GliderCurrentCeiling = 25.0f;
    Level_GliderRadius = 90.0f;
    Level_GliderCentreX = 40.32f;
    Level_GliderCentreZ = 52.09f;
    Level_TargetTime = level == 0x12 ? 1.3f : 0.7f;
    FlyingLevelCompleteTimer = 1.0f;
    FlyingLevelExtro = FireFlyIntroOn = WBIntroOn = 0;
    memset(BattleShipList, 0, sizeof(BattleShipList));
    memset(GunBoatList, 0, sizeof(GunBoatList));
    memset(EnemyZoffa, 0, sizeof(EnemyZoffa));
    memset(GliderBombs, 0, sizeof(GliderBombs));
    BattleShipList[0].active = 1;
    BattleShipList[0].hitpoints = 3;
    BattleShipList[0].pos = (struct nuvec_s){ 0.0f, 0.0f, 30.0f };
    memset(&GameCam[0], 0, sizeof(GameCam[0]));
    NuMtxSetIdentity(&GameCam[0].m);
    pad = (struct nupad_s){ 0 };
    pad.rdata.l_alg_x = pad.rdata.l_alg_y = 127;
}

static struct GLIDERSTRUCT firefly_steer_once(int hz, const NwProfile *p, s32 level, u8 lx, u8 ly, float tiltz,
                                              float tiltx, bool retail)
{
    firefly_at(hz, p, level);
    PlayerGlider.TiltZ = tiltz;
    PlayerGlider.TiltX = tiltx;
    pad.rdata.l_alg_x = lx;
    pad.rdata.l_alg_y = ly;
    if (retail) {
        ControlGlider__retail(&PlayerGlider, &pad);
    } else {
        ControlGlider(&PlayerGlider, &pad);
    }
    return PlayerGlider;
}

static bool firefly_steer_retail(int hz, const NwProfile *p, s32 level, u8 lx, u8 ly, float tiltz, float tiltx)
{
    struct GLIDERSTRUCT r = firefly_steer_once(hz, p, level, lx, ly, tiltz, tiltx, true);
    struct GLIDERSTRUCT t = firefly_steer_once(hz, p, level, lx, ly, tiltz, tiltx, false);
    return memcmp(&r, &t, sizeof(r)) == 0;
}

static void firefly_steer(void)
{
    NwProfile retail = { 0 }, nhanced = { .movement = NW_MOVEMENT_NHANCED }, on = FIREFLY_ONLY(steering);
    NwProfile plain = on;
    plain.movement.firefly.steer_response = plain.movement.firefly.steer_turn = 100;
    plain.movement.firefly.pitch_response = 100;
    for (int hz = 50; hz <= 60; hz += 10) {
        float dt = hz == 50 ? 0.02f : 0.016666668f;
        CHECK(firefly_steer_retail(hz, &retail, 0x12, 255, 0, 0.0f, 0.0f));
        CHECK(firefly_steer_retail(hz, &plain, 0x12, 255, 0, 0.0f, 0.0f));
        CHECK(firefly_steer_retail(hz, &plain, 0x12, 127, 127, 40.0f, -20.0f));
        struct GLIDERSTRUCT r = firefly_steer_once(hz, &retail, 0x12, 255, 0, 0.0f, 0.0f, true);
        struct GLIDERSTRUCT b = firefly_steer_once(hz, &on, 0x12, 255, 0, 0.0f, 0.0f, false);
        CHECK(fabsf(r.DestTiltZ) > 30.0f && fabsf(r.DestTiltX) > 20.0f);
        CHECK(b.DestTiltZ == r.DestTiltZ && b.DestTiltX == r.DestTiltX);
        CHECK(near(r.TiltZ, r.DestTiltZ * (1.0f - powf(2.0f, -dt / 0.1f)), 1e-4f));
        CHECK(near(b.TiltZ, r.DestTiltZ * (1.0f - powf(2.0f, -dt / 0.05f)), 1e-4f));
        CHECK(near(b.TiltX, r.DestTiltX * (1.0f - powf(2.0f, -dt / 0.08f)), 1e-4f));
        CHECK(near(b.AngleY - 30.0f, b.TiltZ * 2.0f * dt * 0.25f, 1e-3f));
        r = firefly_steer_once(hz, &retail, 0x12, 127, 127, 40.0f, 0.0f, true);
        b = firefly_steer_once(hz, &on, 0x12, 127, 127, 40.0f, 0.0f, false);
        CHECK(r.DestTiltZ == 0.0f && near(40.0f - r.TiltZ, 40.0f * (1.0f - powf(2.0f, -dt / 0.05f)), 1e-4f));
        CHECK(near(40.0f - b.TiltZ, 40.0f * (1.0f - powf(2.0f, -dt / 0.025f)), 1e-4f));
        CHECK(firefly_steer_retail(hz, &on, 0xD, 255, 0, 0.0f, 0.0f));
        CHECK(firefly_steer_retail(hz, &on, 0x1A, 255, 0, 0.0f, 0.0f));
        CHECK(firefly_steer_retail(hz, &on, 0x24, 255, 0, 0.0f, 0.0f));
        firefly_at(hz, &nhanced, 0x12);
        PlayerGlider.AutoPilot = 1;
        struct GLIDERSTRUCT a = PlayerGlider;
        ControlGlider__retail(&a, &pad);
        ControlGlider(&PlayerGlider, &pad);
        CHECK(memcmp(&a, &PlayerGlider, sizeof(a)) == 0);
    }
    nw_profile_apply(&retail);
}

static void firefly_fire(bool held)
{
    pad.paddata = held ? 0x40 : 0;
    GliderFire(&PlayerGlider, &pad);
}

static bool firefly_bomb(void)
{
    for (int i = 0; i < 10; i++) {
        if (GliderBombs[i].life) {
            return true;
        }
    }
    return false;
}

static void firefly_lock_on(void)
{
    NwProfile retail = { 0 }, nhanced = { .movement = NW_MOVEMENT_NHANCED }, on = FIREFLY_ONLY(lock_on);
    struct nuvec_s at;
    float progress;
    for (int hz = 50; hz <= 60; hz += 10) {
        firefly_at(hz, &retail, 0x12);
        firefly_fire(true);
        CHECK(PlayerGlider.TargetOn && PlayerGlider.TargetTimer == 1.3f);
        firefly_fire(false);
        CHECK(!PlayerGlider.TargetOn);
        CHECK(!nw_firefly_marker());

        firefly_at(hz, &on, 0x12);
        CHECK(nw_firefly_lock(&at, &progress) == NW_FIREFLY_TARGET && at.z == 30.0f);
        firefly_fire(true);
        CHECK(PlayerGlider.TargetOn && PlayerGlider.TargetTimer == 1.0f && Level_TargetTime == 1.0f);
        firefly_fire(false);
        CHECK(PlayerGlider.TargetOn && nw_firefly_lock(&at, &progress) == NW_FIREFLY_LOCKING);
        CHECK(progress > 0.0f && progress < 0.1f);
        int frames = 1;
        while (PlayerGlider.TargetOn && frames < 2 * hz) {
            if (PlayerGlider.TargetTimer == 0.0f) {
                CHECK(nw_firefly_lock(&at, &progress) == NW_FIREFLY_LOCKED && progress == 1.0f);
            }
            firefly_fire(false);
            frames++;
        }
        CHECK(abs(frames - hz) <= 2);
        CHECK(firefly_bomb() && PlayerGlider.FireTimer == TorpedoTime);
        CHECK(nw_firefly_lock(&at, &progress) == NW_FIREFLY_RELOAD && progress < 0.1f);
        on.movement.firefly.lock_tap = false;
        firefly_at(hz, &on, 0x12);
        firefly_fire(true);
        firefly_fire(false);
        CHECK(!PlayerGlider.TargetOn && nw_firefly_lock(&at, &progress) == NW_FIREFLY_LOST && progress == 1.0f);
        CHECK(at.z == 30.0f);
        on.movement.firefly.lock_tap = true;
        nw_profile_apply(&retail);
        firefly_fire(false);
        CHECK(Level_TargetTime == 1.3f);

        /* The unused airship level shares the lock-on and stays retail's. */
        firefly_at(hz, &nhanced, 0x24);
        PlayerGlider.TargetOn = 1;
        PlayerGlider.TargetTimer = 0.5f;
        PlayerGlider.MovingTargetPoint = &BattleShipList[0].pos;
        firefly_fire(false);
        CHECK(Level_TargetTime == 0.7f);
        CHECK(!PlayerGlider.TargetOn && !nw_firefly_marker());
    }
    nw_profile_apply(&retail);
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    memset(BattleShipList, 0, sizeof(BattleShipList));
    memset(GliderBombs, 0, sizeof(GliderBombs));
}

extern s32 FlyingLevelExtro;
extern s32 WBIntroOn;
extern f32 FlyingLevelCompleteTimer;
extern f32 Level_GliderFloor, Level_GliderCeiling, Level_GliderCurrentCeiling, Level_GliderRadius;
extern f32 Level_GliderCentreX, Level_GliderCentreZ;
extern struct nuvec_s GliderTargetPos;
struct gliderbullet_s {
    struct numtx_s mtx;
    struct nuvec_s vel;
    s16 life;
    s16 lastlife;
};
extern struct gliderbullet_s GliderBullet[64];
extern struct gliderbullet_s *FreeGliderBulletList[64];
extern struct gliderbullet_s *UsedGliderBulletList[];
extern s32 FreeGliderBulletNum, UsedGliderBulletNum;
extern struct zoffa_s EnemyZoffa[4];
void ControlGlider(struct GLIDERSTRUCT *glider, struct nupad_s *pad);
void GliderFire(struct GLIDERSTRUCT *glider, struct nupad_s *pad);

static struct nupad_s glide_pad;

static struct GLIDERSTRUCT glide(const NwProfile *p, int level, const struct GLIDERSTRUCT *g, u8 x, u8 y, u32 buttons)
{
    nw_profile_apply(p);
    Level = level;
    FlyingLevelExtro = WBIntroOn = 0;
    Level_GliderFloor = 16.0f;
    Level_GliderCeiling = Level_GliderCurrentCeiling = 66.0f;
    Level_GliderRadius = 177.5f;
    Level_GliderCentreX = Level_GliderCentreZ = 0.0f;
    PlayerGlider = *g;
    memset(&glide_pad, 0, sizeof(glide_pad));
    glide_pad.rdata.l_alg_x = x;
    glide_pad.rdata.l_alg_y = y;
    glide_pad.paddata = buttons;
    ControlGlider(&PlayerGlider, &glide_pad);
    return PlayerGlider;
}

static bool glide_retail(const NwProfile *p, int level, const struct GLIDERSTRUCT *g, u8 x, u8 y, u32 buttons)
{
    struct GLIDERSTRUCT r = glide(&(NwProfile){ 0 }, level, g, x, y, buttons);
    struct GLIDERSTRUCT t = glide(p, level, g, x, y, buttons);
    return memcmp(&r, &t, sizeof(r)) == 0;
}

static float glide_ease(float h, float dt)
{
    return 1.0f - 1.0f / powf(2.0f, dt / h);
}

static void plane_steering(void)
{
    static const u8 sticks[][2] = { { 0x80, 0x80 }, { 0x80, 0x00 }, { 0xFF, 0x80 }, { 0xA0, 0x60 }, { 0x93, 0x80 },
                                    { 0xC0, 0x20 }, { 0x7F, 0x9F }, { 0x00, 0xFF }, { 0xFF, 0x10 } };
    static const int levels[] = { 0xD, 0x18, 0x24 };
    NwProfile retail = { 0 }, tuned = { .movement = NW_MOVEMENT_NHANCED }, steer = PLANE_ONLY(steering);
    NwProfile own = { .movement = NW_MOVEMENT_RETAIL };
    tuned.movement.plane.deadzone = 10;
    tuned.movement.plane.pitch_response = 250;
    tuned.movement.plane.bank_response = 150;
    tuned.movement.plane.push_dive = true;
    own.movement.plane = tuned.movement.plane;
    steer.movement.plane.deadzone = 25;
    steer.movement.plane.pitch_response = steer.movement.plane.bank_response = 100;
    steer.movement.plane.push_dive = true;
    struct GLIDERSTRUCT states[5] = { 0 };
    for (int i = 0; i < 5; i++) {
        states[i].Position = (struct nuvec_s){ 5.0f, 40.0f, -20.0f };
    }
    states[1].TiltX = 20.0f;
    states[1].TiltZ = -30.0f;
    states[2].BarrelRoll = 1;
    states[2].TiltZ = -10.0f;
    states[3].OverideTiltZ = 0.5f;
    states[3].DestTiltZ = 45.0f;
    states[4].AutoPilot = 1;
    for (int hz = 50; hz <= 60; hz += 10) {
        nw_hz_set(hz);
        float dt = hz == 50 ? 0.02f : 0.016666668f;
        for (size_t s = 0; s < sizeof(sticks) / sizeof(sticks[0]); s++) {
            u8 x = sticks[s][0], y = sticks[s][1];
            for (int g = 0; g < 5; g++) {
                for (size_t l = 0; l < sizeof(levels) / sizeof(levels[0]); l++) {
                    CHECK(glide_retail(&steer, levels[l], &states[g], x, y, 0));
                }
                CHECK(glide_retail(&own, 0x12, &states[g], x, y, 0));
                CHECK(glide_retail(&own, 0x1A, &states[g], x, y, 0));
            }
            CHECK(glide_retail(&tuned, 0xD, &states[4], x, y, 0));
        }
        CHECK(glide_retail(&steer, 0xD, &states[0], 0x80, 0x80, 0x1000));

        /* Full forward in Tornado Alley: retail's 0.5 s nose-down at 2.5 times the pace. */
        struct GLIDERSTRUCT r = glide(&retail, 0xD, &states[0], 0x7F, 0x00, 0);
        struct GLIDERSTRUCT n = glide(&tuned, 0xD, &states[0], 0x7F, 0x00, 0);
        CHECK(near(r.DestTiltX, -40.0f, 1e-4f) && n.DestTiltX == r.DestTiltX);
        CHECK(near(r.TiltX, r.DestTiltX * glide_ease(0.5f, dt), 1e-4f));
        CHECK(near(n.TiltX, n.DestTiltX * glide_ease(0.2f, dt), 1e-4f));
        n = glide(&tuned, 0xD, &states[1], 0x80, 0x80, 0);
        CHECK(n.DestTiltX == 0.0f && near(n.TiltX, 20.0f - 20.0f * glide_ease(0.4f, dt), 1e-4f));
        CHECK(n.DestTiltZ == 0.0f && near(n.TiltZ, -30.0f + 30.0f * glide_ease(0.05f / 1.5f, dt), 1e-4f));
        /* Atmospheric Pressure's 0.2 s at 0.08 s, its bank's 0.1 s at 1.5 times. */
        n = glide(&tuned, 0x18, &states[0], 0xFF, 0x00, 0);
        CHECK(n.DestTiltX < -20.0f && near(n.TiltX, n.DestTiltX * glide_ease(0.08f, dt), 1e-4f));
        CHECK(n.DestTiltZ > 40.0f && near(n.TiltZ, n.DestTiltZ * glide_ease(0.1f / 1.5f, dt), 1e-4f));
        r = glide(&retail, 0x18, &states[0], 0xFF, 0x00, 0);
        CHECK(near(r.TiltZ, r.DestTiltZ * glide_ease(0.1f, dt), 1e-4f));
        n = glide(&tuned, 0xD, &states[3], 0xFF, 0x80, 0);
        r = glide(&retail, 0xD, &states[3], 0xFF, 0x80, 0);
        CHECK(n.TiltZ == r.TiltZ);
        CHECK(glide_retail(&tuned, 0xD, &states[2], 0x80, 0x80, 0));

        CHECK(glide(&retail, 0xD, &states[0], 0x7F + 20, 0x7F, 0).InputX == 0.0f);
        n = glide(&tuned, 0xD, &states[0], 0x7F + 20, 0x7F, 0);
        CHECK(n.InputX > 0.05f && n.InputX < 0.1f && n.DestTiltZ > 0.0f);
        CHECK(glide(&tuned, 0xD, &states[0], 0x7F + 12, 0x7F, 0).InputX == 0.0f);
        CHECK(near(glide(&tuned, 0xD, &states[0], 0x7F + 126, 0x7F, 0).InputX, 1.0f, 1e-4f));

        NwProfile climb = tuned;
        climb.movement.plane.push_dive = false;
        CHECK(near(glide(&climb, 0xD, &states[0], 0x7F, 0x00, 0).DestTiltX, 40.0f, 1e-4f));
        CHECK(glide(&climb, 0xD, &states[0], 0x7F, 0xFF, 0).DestTiltX < -39.0f);
        CHECK(near(glide(&climb, 0x18, &states[0], 0x80, 0x80, 0x1000).DestTiltX, 40.0f, 1e-4f));
        CHECK(near(glide(&tuned, 0x18, &states[0], 0x80, 0x80, 0x1000).DestTiltX, -40.0f, 1e-4f));
    }
    nw_profile_apply(&retail);
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    Level = 0;
}

static struct gliderbullet_s *plane_shot(const NwProfile *p)
{
    nw_profile_apply(p);
    Level = 0xD;
    FlyingLevelExtro = WBIntroOn = 0;
    FlyingLevelCompleteTimer = 1.5f;
    GameCam[0].pos = (struct nuvec_s){ 0.0f, 0.0f, 0.0f };
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    PlayerGlider.Cre = &Character[0];
    for (int i = 0; i < 64; i++) {
        FreeGliderBulletList[i] = &GliderBullet[i];
    }
    FreeGliderBulletNum = 64;
    UsedGliderBulletNum = 0;
    memset(&glide_pad, 0, sizeof(glide_pad));
    glide_pad.paddata = 0x40;
    GliderFire(&PlayerGlider, &glide_pad);
    return UsedGliderBulletNum == 1 ? UsedGliderBulletList[0] : NULL;
}

static float DotProduct(const struct nuvec_s *a, const struct nuvec_s *b)
{
    return a->x * b->x + a->y * b->y + a->z * b->z;
}

static float plane_off(const struct gliderbullet_s *b, struct nuvec_s to)
{
    struct nuvec_s d = { to.x - b->mtx._30, to.y - b->mtx._31, to.z - b->mtx._32 }, v = b->vel;
    return DotProduct(&d, &v) / (NuVecMag(&d) * NuVecMag(&v));
}

static float plane_tracer(const struct gliderbullet_s *b)
{
    struct nuvec_s z = { b->mtx._20, b->mtx._21, b->mtx._22 }, v = b->vel;
    return DotProduct(&z, &v) / (NuVecMag(&z) * NuVecMag(&v));
}

static float plane_miss(const struct gliderbullet_s *b, float dt, struct nuvec_s pos, struct nuvec_s vel)
{
    struct nuvec_s rel = { b->mtx._30 - pos.x, b->mtx._31 - pos.y, b->mtx._32 - pos.z };
    struct nuvec_s dv = { b->vel.x / dt - vel.x, b->vel.y / dt - vel.y, b->vel.z / dt - vel.z };
    float t = -DotProduct(&rel, &dv) / DotProduct(&dv, &dv);
    struct nuvec_s at = { rel.x + dv.x * t, rel.y + dv.y * t, rel.z + dv.z * t };
    return NuVecMag(&at);
}

static void plane_aim(void)
{
    NwProfile retail = { 0 }, aim = PLANE_ONLY(aim);
    aim.movement.plane.aim_assist = 0;
    memset(EnemyZoffa, 0, sizeof(EnemyZoffa));
    for (int hz = 50; hz <= 60; hz += 10) {
        nw_hz_set(hz);
        float dt = hz == 50 ? 0.02f : 0.016666668f;
        /* Retail's shot drops 6 in 50, the reticle 8.5. */
        struct gliderbullet_s *b = plane_shot(&retail);
        CHECK(b && near(b->vel.y, -6.0f * dt, 1e-4f) && near(b->vel.z, -50.0f * dt, 1e-4f));
        CHECK(b && plane_off(b, GliderTargetPos) < 0.9995f);
        float speed = b ? NuVecMag(&b->vel) : 0.0f, tracer = b ? plane_tracer(b) : 0.0f;
        b = plane_shot(&aim);
        CHECK(b && plane_off(b, GliderTargetPos) > 0.99999f && near(NuVecMag(&b->vel), speed, 1e-5f));
        CHECK(b && near(plane_tracer(b), tracer, 1e-4f));
        /* The assist leads a UFO 1.5 degrees off the reticle; at 5.7 degrees or out of reach it is left alone. */
        aim.movement.plane.aim_assist = 3;
        EnemyZoffa[0].active = 1;
        EnemyZoffa[0].pos = (struct nuvec_s){ -4.5f, -10.06f, -59.15f };
        EnemyZoffa[0].vel = (struct nuvec_s){ 5.0f, 0.0f, 0.0f };
        b = plane_shot(&aim);
        CHECK(b && plane_miss(b, dt, EnemyZoffa[0].pos, EnemyZoffa[0].vel) < 0.05f);
        CHECK(b && plane_off(b, GliderTargetPos) < 0.9999f);
        EnemyZoffa[0].pos = (struct nuvec_s){ 6.0f, -10.06f, -59.15f };
        EnemyZoffa[0].vel = (struct nuvec_s){ 0.0f, 0.0f, 0.0f };
        b = plane_shot(&aim);
        CHECK(b && plane_off(b, GliderTargetPos) > 0.99999f);
        EnemyZoffa[0].pos = (struct nuvec_s){ 0.0f, -20.0f, -150.0f };
        b = plane_shot(&aim);
        CHECK(b && plane_off(b, GliderTargetPos) > 0.99999f);
        memset(EnemyZoffa, 0, sizeof(EnemyZoffa));
        aim.movement.plane.aim_assist = 0;
        nw_profile_apply(&aim);
        Level = 0x18;
        CHECK(!nw_plane_fire(&PlayerGlider, &glide_pad));
    }
    nw_profile_apply(&retail);
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    UsedGliderBulletNum = 0;
    Level = 0;
}

static int plane_burst(const NwProfile *p, int level, int frames, int gap)
{
    nw_profile_apply(p);
    Level = level;
    FlyingLevelExtro = WBIntroOn = 0;
    FlyingLevelCompleteTimer = 1.5f;
    player = &Character[0];
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    PlayerGlider.Cre = &Character[0];
    memset(&glide_pad, 0, sizeof(glide_pad));
    int shots = 0;
    for (int f = 0; f < frames; f++) {
        for (int i = 0; i < 64; i++) {
            FreeGliderBulletList[i] = &GliderBullet[i];
        }
        FreeGliderBulletNum = 64;
        UsedGliderBulletNum = 0;
        glide_pad.paddata = f >= gap && f < gap + 20 ? 0 : 0x40;
        GliderFire(&PlayerGlider, &glide_pad);
        shots += UsedGliderBulletNum;
    }
    return shots;
}

static void plane_fire_rate(void)
{
    NwProfile retail = { 0 }, fire = PLANE_ONLY(fire);
    for (int hz = 50; hz <= 60; hz += 10) {
        nw_hz_set(hz);
        CHECK(plane_burst(&retail, 0xD, 2 * hz, 1000) == (2 * hz - 1) / (hz == 50 ? 6 : 7) + 1);
        CHECK(plane_burst(&retail, 0x18, 2 * hz, 1000) == (2 * hz - 1) / (hz == 50 ? 6 : 7) + 1);
        for (int rate = 5; rate <= 30; rate++) {
            fire.movement.plane.fire_rate = rate;
            CHECK(plane_burst(&fire, 0xD, 2 * hz, 1000) == 2 * rate);
            CHECK(plane_burst(&fire, 0x18, 2 * hz, 1000) == 2 * rate);
        }
        fire.movement.plane.fire_rate = 7;
        CHECK(plane_burst(&fire, 0xD, hz + 20 + hz, hz) == 2 * 7);
        CHECK(plane_burst(&fire, 0x1A, 2 * hz, 1000) == plane_burst(&retail, 0x1A, 2 * hz, 1000));
        CHECK(!nw_plane_fire(&PlayerGlider, &glide_pad));
        Level = 0x24;
        CHECK(!nw_plane_fire(&PlayerGlider, &glide_pad));
    }
    nw_profile_apply(&retail);
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    UsedGliderBulletNum = 0;
    Level = 0;
}

extern f32 WBBULLETSPEED;
s32 CollideGliderBullets(struct nuvec_s *pos, f32 radius, s32 enemy, f32 yscale, s32 debris, s32 reflect);

static struct gliderbullet_s *plane_shot_at(const NwProfile *p, int level)
{
    nw_profile_apply(p);
    Level = level;
    FlyingLevelExtro = WBIntroOn = 0;
    FlyingLevelCompleteTimer = 1.5f;
    player = &Character[0];
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    PlayerGlider.Cre = &Character[0];
    for (int i = 0; i < 64; i++) {
        FreeGliderBulletList[i] = &GliderBullet[i];
    }
    FreeGliderBulletNum = 64;
    UsedGliderBulletNum = 0;
    memset(&glide_pad, 0, sizeof(glide_pad));
    glide_pad.paddata = 0x40;
    GliderFire(&PlayerGlider, &glide_pad);
    return UsedGliderBulletNum == 1 ? UsedGliderBulletList[0] : NULL;
}

static bool plane_swept_hit(const NwProfile *p, s16 life, s16 lastlife)
{
    nw_profile_apply(p);
    Level = 0xD;
    for (int i = 0; i < 64; i++) {
        FreeGliderBulletList[i] = &GliderBullet[i];
    }
    FreeGliderBulletNum = 63;
    UsedGliderBulletNum = 1;
    UsedGliderBulletList[0] = &GliderBullet[63];
    memset(&GliderBullet[63], 0, sizeof(GliderBullet[63]));
    GliderBullet[63].mtx._32 = -3.0f;
    GliderBullet[63].vel.z = -3.0f;
    GliderBullet[63].life = life;
    GliderBullet[63].lastlife = lastlife;
    struct nuvec_s target = { 0.0f, 0.0f, -1.5f };
    s32 hit = CollideGliderBullets(&target, 0.6f, 0, 1.0f, 0, 0);
    CHECK(hit ? UsedGliderBulletNum == 0 : UsedGliderBulletNum == 1 && GliderBullet[63].mtx._32 == -3.0f);
    return hit != 0;
}

static void plane_bullets(void)
{
    NwProfile retail = { 0 }, tuned = PLANE_ONLY(bullets);
    tuned.movement.plane.bullet_speed = 200;
    tuned.movement.plane.bullet_reach = 150;
    const int levels[] = { 0xD, 0x18 };
    for (int hz = 50; hz <= 60; hz += 10) {
        nw_hz_set(hz);
        for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); i++) {
            struct gliderbullet_s *b = plane_shot_at(&retail, levels[i]);
            CHECK(b != NULL);
            float speed = b ? NuVecMag(&b->vel) : 0.0f, reach = b ? speed * b->life : 0.0f;
            b = plane_shot_at(&tuned, levels[i]);
            CHECK(b && near(NuVecMag(&b->vel), speed * 2.0f, 1e-4f));
            CHECK(b && near(NuVecMag(&b->vel) * b->life, reach * 1.5f, speed) && b->lastlife == b->life + 1);
            CHECK(WBBULLETSPEED == 200.0f);
        }
        plane_shot_at(&tuned, 0x1A);
        CHECK(UsedGliderBulletNum == 2 && !nw_plane_fire(&PlayerGlider, &glide_pad));
    }
    NwProfile sweep = tuned;
    sweep.movement.plane.bullet_speed = 300;
    CHECK(plane_swept_hit(&sweep, 10, 20));
    CHECK(!plane_swept_hit(&sweep, 10, 11));
    sweep.movement.plane.bullet_speed = 100;
    CHECK(!plane_swept_hit(&sweep, 10, 20));
    CHECK(!plane_swept_hit(&retail, 10, 20));
    nw_profile_apply(&retail);
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    UsedGliderBulletNum = 0;
    Level = 0;
}

extern f32 Level_GliderSpeed;
extern f32 WBTILTXSCALE;
extern f32 WBTILTZSCALE;
void ProcessGliderMovement(struct GLIDERSTRUCT *glider, f32 dt);
void ProcessGliderMovementWB(struct GLIDERSTRUCT *glider);

static struct GLIDERSTRUCT plane_fly(const NwProfile *p, int level, float speed)
{
    nw_profile_apply(p);
    Level = level;
    FlyingLevelExtro = WBIntroOn = 0;
    Level_GliderFloor = 16.0f;
    Level_GliderCeiling = Level_GliderCurrentCeiling = 66.0f;
    Level_GliderRadius = 177.5f;
    Level_GliderCentreX = Level_GliderCentreZ = 0.0f;
    Level_GliderSpeed = speed;
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    PlayerGlider.Cre = &Character[0];
    PlayerGlider.Position = (struct nuvec_s){ 5.0f, 40.0f, -20.0f };
    PlayerGlider.Speed = -13.0f;
    PlayerGlider.TiltX = 10.0f;
    PlayerGlider.TiltZ = 30.0f;
    for (int i = 0; i < nw_hz; i++) {
        if (level == 0x18) {
            ProcessGliderMovementWB(&PlayerGlider);
        } else {
            ProcessGliderMovement(&PlayerGlider, NW_HZ(0.02f, 0.016666668f));
        }
    }
    return PlayerGlider;
}

static void plane_speed(void)
{
    static const int levels[] = { 0xD, 0x24 };
    NwProfile retail = { 0 }, fast = PLANE_ONLY(speed);
    fast.movement.plane.flight_speed = 150;
    for (int hz = 50; hz <= 60; hz += 10) {
        nw_hz_set(hz);
        struct GLIDERSTRUCT r, n;
        for (int l = 0; l < 2; l++) {
            r = plane_fly(&retail, levels[l], 19.5f);
            n = plane_fly(&fast, levels[l], 13.0f);
            CHECK(memcmp(&r, &n, sizeof(r)) == 0 && Level_GliderSpeed == 13.0f);
            r = plane_fly(&retail, levels[l], 13.0f);
            CHECK(n.Speed < r.Speed - 2.0f);
        }
        r = plane_fly(&retail, 0x18, 0.0f);
        n = plane_fly(&fast, 0x18, 0.0f);
        CHECK(near(r.Velocity.x, -3.0f, 1e-4f) && near(r.Velocity.y, 2.0f, 1e-4f));
        CHECK(near(n.Velocity.x, -4.5f, 1e-4f) && near(n.Velocity.y, 3.0f, 1e-4f));
        CHECK(WBTILTXSCALE == 0.2f && WBTILTZSCALE == -0.1f);
        r = plane_fly(&retail, 0x12, 8.0f);
        n = plane_fly(&fast, 0x12, 8.0f);
        CHECK(memcmp(&r, &n, sizeof(r)) == 0);
    }
    nw_profile_apply(&retail);
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    Level_GliderSpeed = 0.0f;
    Level = 0;
}

extern struct GLIDERSTRUCT PlayerGlider;
extern f32 CRASHTEROIDSSeekTiltXTimeZero;
extern f32 CRASHTEROIDSSeekTiltXTimeNonZero;
extern f32 SeekTiltZZero;
extern f32 SeekTiltZNonZero;
extern f32 Level_GliderSpeed;
extern f32 Level_GliderFloor;
extern f32 Level_GliderCeiling;
extern f32 Level_GliderCurrentCeiling;
extern f32 Level_GliderRadius;
extern f32 FlyingLevelCompleteTimer;
extern s32 FlyingLevelExtro;
extern struct nuvec_s GliderTargetPos;
extern struct nuvec_s SpaceFirePosA;
extern struct nuvec_s SpaceFirePosB;
extern struct zoffa_s EnemyZoffa[4];
extern struct satellite_s SatelliteList[9];
extern unsigned char AsteroidList[];
void ControlGlider(struct GLIDERSTRUCT *glider, struct nupad_s *pad);
void ProcessGliderMovement(struct GLIDERSTRUCT *glider, f32 dt);
void GliderFire(struct GLIDERSTRUCT *glider, struct nupad_s *pad);
s32 CollideGliderBullets(struct nuvec_s *pos, f32 radius, s32 enemy, f32 yscale, s32 debris, s32 reflect);

/* vel is a frame's. */
typedef struct gliderbullet_s Bolt;
extern s32 FreeGliderBulletNum;
extern s32 UsedGliderBulletNum;

#define SPACE_LEVEL 0x1A

static void space_at(int hz, const NwProfile *p)
{
    nw_hz_set(hz);
    nw_profile_apply(p);
    Level = SPACE_LEVEL;
    CRASHTEROIDSSeekTiltXTimeZero = 1.0f;
    CRASHTEROIDSSeekTiltXTimeNonZero = 0.5f;
    SeekTiltZZero = 0.05f;
    SeekTiltZNonZero = 0.1f;
    Level_GliderSpeed = 8.0f;
    Level_GliderFloor = -30.0f;
    Level_GliderCeiling = Level_GliderCurrentCeiling = 35.0f;
    Level_GliderRadius = 180.0f;
    FlyingLevelExtro = 0;
    FlyingLevelCompleteTimer = 1.5f;
    SpaceFirePosA = (struct nuvec_s){ 0.75f, -0.1f, 0.0f };
    SpaceFirePosB = (struct nuvec_s){ -0.75f, -0.1f, 0.0f };
    memset(&PlayerGlider, 0, sizeof(PlayerGlider));
    PlayerGlider.Cre = &Character[0];
    PlayerGlider.HitPoints = 100;
    player = &Character[0];
    memset(EnemyZoffa, 0, sizeof(EnemyZoffa));
    memset(SatelliteList, 0, sizeof(SatelliteList));
    memset(AsteroidList, 0, 100 * 0x4C);
    for (int i = 0; i < 64; i++) {
        FreeGliderBulletList[i] = &GliderBullet[i];
    }
    FreeGliderBulletNum = 64;
    UsedGliderBulletNum = 0;
    memset(&pad, 0, sizeof(pad));
    pad.rdata.l_alg_x = pad.rdata.l_alg_y = 127;
}

static struct GLIDERSTRUCT space_steer(int hz, const NwProfile *p, u8 x, u8 y, int frames)
{
    space_at(hz, p);
    pad.rdata.l_alg_x = x;
    pad.rdata.l_alg_y = y;
    for (int i = 0; i < frames; i++) {
        ControlGlider(&PlayerGlider, &pad);
    }
    return PlayerGlider;
}

static bool space_as_retail(int hz, const NwProfile *p, int level, s32 autopilot)
{
    struct GLIDERSTRUCT r;
    for (int run = 0; run < 2; run++) {
        space_at(hz, run ? p : &(NwProfile){ 0 });
        Level = level;
        PlayerGlider.AutoPilot = autopilot;
        PlayerGlider.Speed = -8.0f;
        pad.rdata.l_alg_x = 200;
        pad.rdata.l_alg_y = 40;
        for (int i = 0; i < hz; i++) {
            ControlGlider(&PlayerGlider, &pad);
            ProcessGliderMovement(&PlayerGlider, NW_HZ(0.02f, 0.016666668f));
        }
        if (!run) {
            r = PlayerGlider;
        }
    }
    return memcmp(&r, &PlayerGlider, sizeof(r)) == 0;
}

static void space_steering(void)
{
    NwProfile retail = { 0 }, on = SPACE_ONLY(steering), nhanced = { .movement = NW_MOVEMENT_NHANCED };
    NwProfile own = { .movement = NW_MOVEMENT_RETAIL };
    own.movement.spacefighter = nhanced.movement.spacefighter;
    s32 level = Level;
    for (int hz = 50; hz <= 60; hz += 10) {
        float dt = hz == 50 ? 0.02f : 0.016666668f;
        /* Climb and dive: half way in the PS2's 0.5 s, in 0.2 s at 250 %. */
        CHECK(near(space_steer(hz, &retail, 127, 0, hz / 2).TiltX, -20.0f, 1e-3f));
        CHECK(near(space_steer(hz, &on, 127, 0, hz / 5).TiltX, -20.0f, 1e-3f));
        struct GLIDERSTRUCT r = space_steer(hz, &retail, 255, 127, 3), b = space_steer(hz, &on, 255, 127, 3);
        CHECK(near(fabsf(r.TiltZ), 60.0f * (1.0f - exp2f(-3.0f * dt / 0.1f)), 1e-2f));
        CHECK(near(fabsf(b.TiltZ), 60.0f * (1.0f - exp2f(-3.0f * dt * 1.5f / 0.1f)), 1e-2f));
        CHECK(CRASHTEROIDSSeekTiltXTimeNonZero == 0.5f && SeekTiltZNonZero == 0.1f);
        CHECK(space_steer(hz, &retail, 127, 107, 1).InputZ == 0.0f);
        r = space_steer(hz, &on, 127, 107, 1);
        CHECK(r.InputZ > 0.05f && r.InputZ < 0.1f && pad.rdata.l_alg_y == 107);
        CHECK(space_steer(hz, &on, 127, 0, 1).InputZ == 1.0f);
        on.movement.spacefighter.deadzone = 25;
        CHECK(space_steer(hz, &on, 127, 107, 1).InputZ == 0.0f);
        on.movement.spacefighter.deadzone = 10;
        space_at(hz, &retail);
        PlayerGlider.TiltZ = 30.0f;
        ProcessGliderMovement(&PlayerGlider, dt);
        CHECK(near(PlayerGlider.AngleY, 60.0f * dt, 1e-4f));
        space_at(hz, &on);
        PlayerGlider.TiltZ = 30.0f;
        ProcessGliderMovement(&PlayerGlider, dt);
        CHECK(near(PlayerGlider.AngleY, 75.0f * dt, 1e-4f));
        CHECK(!space_as_retail(hz, &nhanced, SPACE_LEVEL, 0));
        CHECK(space_as_retail(hz, &nhanced, SPACE_LEVEL, 1));
        CHECK(space_as_retail(hz, &own, 0xD, 0));
        CHECK(space_as_retail(hz, &own, 0x12, 0));
    }
    nw_profile_apply(&retail);
    Level = level;
}

static void space_roll(void)
{
    NwProfile retail = { 0 }, on = SPACE_ONLY(roll);
    s32 level = Level;
    for (int hz = 50; hz <= 60; hz += 10) {
        float r = 0.0f;
        for (int run = 0; run < 3; run++) {
            on.movement.spacefighter.roll_kept = run == 2 ? 0 : 100;
            space_at(hz, run ? &on : &retail);
            PlayerGlider.Speed = -8.0f;
            PlayerGlider.BarrelRoll = 3;
            for (int i = 0; i < hz; i++) {
                ProcessGliderMovement(&PlayerGlider, NW_HZ(0.02f, 0.016666668f));
            }
            CHECK(Level_GliderSpeed == 8.0f);
            if (run == 0) {
                /* A second of a roll: half way to an eighth of the speed. */
                r = PlayerGlider.Speed;
                CHECK(near(r, -4.5f, 1e-3f));
            }
            CHECK(run == 1 ? PlayerGlider.Speed == -8.0f : PlayerGlider.Speed == r);
        }
    }
    nw_profile_apply(&retail);
    Level = level;
}

static void space_fire(int hz, const NwProfile *p, bool fire, const struct nuvec_s *ufo)
{
    space_at(hz, p);
    if (ufo) {
        EnemyZoffa[0].active = 1;
        EnemyZoffa[0].pos = *ufo;
    }
    PlayerGlider.Position = (struct nuvec_s){ 1.0f, 2.0f, 3.0f };
    PlayerGlider.TiltX = 10.0f;
    PlayerGlider.TiltZ = 5.0f;
    PlayerGlider.AngleY = 30.0f;
    pad.paddata = fire ? 0x40 : 0;
    GliderFire(&PlayerGlider, &pad);
}

static struct nuvec_s bolt_pos(const Bolt *b)
{
    return (struct nuvec_s){ b->mtx._30, b->mtx._31, b->mtx._32 };
}

static float off_line(struct nuvec_s p, struct nuvec_s o, struct nuvec_s d, float *along)
{
    struct nuvec_s r = { p.x - o.x, p.y - o.y, p.z - o.z };
    *along = r.x * d.x + r.y * d.y + r.z * d.z;
    r = (struct nuvec_s){ r.x - d.x * *along, r.y - d.y * *along, r.z - d.z * *along };
    return sqrtf(r.x * r.x + r.y * r.y + r.z * r.z);
}

static float degrees(struct nuvec_s a, struct nuvec_s b)
{
    float c = (a.x * b.x + a.y * b.y + a.z * b.z) / (NuVecMag(&a) * NuVecMag(&b));
    return acosf(fminf(c, 1.0f)) * 180.0f / 3.14159265f;
}

static void space_aim(void)
{
    NwProfile retail = { 0 }, on = SPACE_ONLY(aim);
    s32 level = Level;
    for (int hz = 50; hz <= 60; hz += 10) {
        space_fire(hz, &retail, true, NULL);
        CHECK(UsedGliderBulletNum == 2);
        Bolt a = *UsedGliderBulletList[0], b = *UsedGliderBulletList[1];
        struct nuvec_s old = GliderTargetPos;
        struct nuvec_s mid = { (a.mtx._30 + b.mtx._30) * 0.5f, (a.mtx._31 + b.mtx._31) * 0.5f,
                               (a.mtx._32 + b.mtx._32) * 0.5f };
        struct nuvec_s dir = { a.vel.x + b.vel.x, a.vel.y + b.vel.y, a.vel.z + b.vel.z };
        NuVecNorm(&dir, &dir);
        float along;
        CHECK(off_line(old, mid, dir, &along) > 2.0f);
        space_fire(hz, &on, true, NULL);
        CHECK(UsedGliderBulletNum == 2 && memcmp(&a, UsedGliderBulletList[0], sizeof(a)) == 0 &&
              memcmp(&b, UsedGliderBulletList[1], sizeof(b)) == 0);
        CHECK(off_line(GliderTargetPos, mid, dir, &along) < 0.05f && near(along, 61.0f, 0.01f));
        struct nuvec_s aimed = GliderTargetPos;
        space_fire(hz, &on, false, NULL);
        CHECK(UsedGliderBulletNum == 0 && memcmp(&aimed, &GliderTargetPos, sizeof(aimed)) == 0);
        space_at(hz, &retail);
        Level = 0xD;
        PlayerGlider.FireTimer = 1.0f;
        GliderFire(&PlayerGlider, &pad);
        old = GliderTargetPos;
        space_at(hz, &on);
        Level = 0xD;
        PlayerGlider.FireTimer = 1.0f;
        GliderFire(&PlayerGlider, &pad);
        CHECK(memcmp(&old, &GliderTargetPos, sizeof(old)) == 0);
    }
    nw_profile_apply(&retail);
    Level = level;
}

/* One of Coco's shots at (x, 0, z), its last step of 2.4 from +z. */
static Bolt *space_bolt(float x, float z, s16 life)
{
    Bolt *b = &GliderBullet[0];
    memset(b, 0, sizeof(*b));
    b->mtx._00 = b->mtx._11 = b->mtx._22 = b->mtx._33 = 1.0f;
    b->mtx._30 = x;
    b->mtx._32 = z;
    b->vel.z = -2.4f;
    b->life = life;
    b->lastlife = 38;
    UsedGliderBulletList[0] = b;
    UsedGliderBulletNum = 1;
    FreeGliderBulletNum = 0;
    return b;
}

static void space_sweep(void)
{
    NwProfile retail = { 0 }, on = SPACE_ONLY(aim);
    struct nuvec_s centre = { 0.0f, 0.0f, 0.0f };
    s32 level = Level;
    for (int hz = 50; hz <= 60; hz += 10) {
        space_at(hz, &retail);
        space_bolt(0.0f, -1.3f, 30);
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.0f, 0, 0) == 0 && UsedGliderBulletNum == 1);
        space_at(hz, &on);
        space_bolt(0.0f, -1.3f, 30);
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.0f, 0, 0) == 1 && UsedGliderBulletNum == 0);
        /* The step passes 0.9 under it: 1.35 with y scaled by 1.5. */
        space_at(hz, &on);
        Bolt *b = space_bolt(0.0f, -1.3f, 30);
        b->mtx._31 = -0.9f;
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.5f, 0, 0) == 0);
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.0f, 0, 0) == 1);
        space_at(hz, &on);
        b = space_bolt(1.5f, -1.3f, 30);
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.0f, 0, 0) == 0 && UsedGliderBulletNum == 1);
        CHECK(b->mtx._30 == 1.5f && b->mtx._31 == 0.0f && b->mtx._32 == -1.3f);
        space_at(hz, &on);
        space_bolt(0.0f, -1.3f, NW_HZ(37, 45));
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.0f, 0, 0) == 0);
        space_at(hz, &on);
        space_bolt(0.0f, -1.3f, 30);
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.0f, 0, 1) == 0);
        on.movement.spacefighter.aim_sweep = false;
        space_at(hz, &on);
        space_bolt(0.0f, -1.3f, 30);
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.0f, 0, 0) == 0);
        on.movement.spacefighter.aim_sweep = true;
        space_at(hz, &on);
        Level = 0xD;
        space_bolt(0.0f, -1.3f, 30);
        CHECK(CollideGliderBullets(&centre, 1.0f, 0, 1.0f, 0, 0) == 0);
    }
    nw_profile_apply(&retail);
    Level = level;
}

static void space_assist(void)
{
    NwProfile retail = { 0 }, on = SPACE_ONLY(aim_assist);
    s32 level = Level;
    for (int hz = 50; hz <= 60; hz += 10) {
        space_fire(hz, &retail, true, NULL);
        Bolt a = *UsedGliderBulletList[0];
        struct nuvec_s from = bolt_pos(&a), dir = a.vel, up = { 0.0f, 1.0f, 0.0f }, side;
        NuVecNorm(&dir, &dir);
        NuVecCross(&side, &dir, &up);
        NuVecNorm(&side, &side);
        for (int off = 3; off <= 10; off += 7) {
            float r = off * 3.14159265f / 180.0f;
            struct nuvec_s ufo = { from.x + 40.0f * (dir.x * cosf(r) + side.x * sinf(r)),
                                   from.y + 40.0f * (dir.y * cosf(r) + side.y * sinf(r)),
                                   from.z + 40.0f * (dir.z * cosf(r) + side.z * sinf(r)) };
            space_fire(hz, &on, true, &ufo);
            Bolt c = *UsedGliderBulletList[0];
            struct nuvec_s to = { ufo.x - from.x, ufo.y - from.y, ufo.z - from.z };
            if (off == 3) {
                CHECK(near(degrees(c.vel, to), 0.75f, 0.1f) && near(NuVecMag(&c.vel), NuVecMag(&a.vel), 1e-4f));
                struct nuvec_s fa = { a.mtx._20, a.mtx._21, a.mtx._22 }, fc = { c.mtx._20, c.mtx._21, c.mtx._22 };
                CHECK(near(degrees(fa, fc), degrees(a.vel, c.vel), 0.05f));
                on.movement.spacefighter.assist_pull = 0;
                space_fire(hz, &on, true, &ufo);
                CHECK(memcmp(&a, UsedGliderBulletList[0], sizeof(a)) == 0);
                on.movement.spacefighter.assist_pull = 75;
            } else {
                CHECK(memcmp(&a, &c, sizeof(a)) == 0);
            }
        }
    }
    nw_profile_apply(&retail);
    Level = level;
}

extern struct MoveInfo GyroMoveInfo;
extern u16 best_railangle;
extern f32 NuTrigTable[];
extern struct crategroup_s CrateGroup[];
extern struct cratecube_s Crate[];
extern s32 CRATEGROUPCOUNT;
extern f32 CRATEHOPSPEED;
extern s32 level_part_2;

static RailPosition jet_rail;
static struct nupad_s jet_pad;
static struct nuvec_s jet_retail; /* MovePlayer's own step in the last frame */

static void jet_at(int hz, const NwProfile *p)
{
    nw_hz_set(hz);
    nw_profile_apply(p);
    GyroMoveInfo.WALKSPEED = NW_HZ(0.06f, 0.050000004f);
    GyroMoveInfo.RUNSPEED = NW_HZ(0.089999996f, 0.075f);
    memset(&Character[0], 0, sizeof(Character[0]));
    VEHICLECONTROL = 1;
    Character[0].obj.vehicle = 0x3B;
    best_cRPos = &jet_rail;
    best_railangle = 0x3000;
    Character[0].obj.hdg = Character[0].obj.thdg = best_railangle;
    Level = 15;
    GameTimer.frame = 1000;
}

/* A frame of MovePlayer's flight on the rail (game/creature.c) around the hooks; dx and dz are the stick. */
static void jet_frame(u32 buttons, float dx, float dz)
{
    struct creature_s *c = &Character[0];
    const struct MoveInfo *mi = &GyroMoveInfo;
    u16 a = best_railangle;
    jet_pad.paddata = buttons;
    c->obj.pad_dx = dx;
    c->obj.pad_dz = dz;
    c->obj.pad_speed = dx != 0.0f || dz != 0.0f ? mi->RUNSPEED : 0.0f;
    nw_jetpack_before(c, &jet_pad);
    struct nuvec_s b = { 0.0f, 0.0f, 0.0f };
    float t = 0.333f;
    if (c->obj.pad_speed > 0.0f && c->tap == 0) {
        b.x = dx * mi->WALKSPEED;
        b.y = -dz * mi->WALKSPEED;
        NuVecRotateY(&b, &b, a);
        t = 1.0f;
    }
    u32 held = buttons & 0x60;
    if (c->tap == 0 && (held == 0x40 || held == 0x20)) {
        int dir = held == 0x40 ? 0 : 1;
        if (c->obj.direction != dir) {
            c->obj.direction = (signed char)dir;
            c->tap = NW_HZ(0x19, 0x1E);
        } else {
            float s = dir ? -mi->RUNSPEED : mi->RUNSPEED;
            b.x += NuTrigTable[a] * s;
            b.z += NuTrigTable[(u16)(a + 0x4000)] * s;
            t = 1.0f;
        }
    }
    float f = t * NW_HZ(0.02f, 0.016666668f);
    c->obj.thdg = (u16)(a + (c->obj.direction == 1 ? 0x8000 : 0));
    c->obj.mom.x += (b.x - c->obj.mom.x) * f;
    c->obj.mom.y += (b.y - c->obj.mom.y) * f;
    c->obj.mom.z += (b.z - c->obj.mom.z) * f;
    int turn = (s16)(u16)(c->obj.thdg - c->obj.hdg);
    if (c->tap != 0 && turn < 0) {
        turn += 0x10000;
    }
    c->obj.hdg += (short)(turn >> 4);
    jet_retail = c->obj.mom;
    nw_jetpack_accel(&c->obj.mom);
    if (c->tap != 0) {
        c->tap--;
    }
    nw_jetpack_after(c);
    GameTimer.frame++;
}

static float jet_xz(void)
{
    const struct nuvec_s *m = &Character[0].obj.mom;
    return sqrtf(m->x * m->x + m->z * m->z);
}

static bool jet_unchanged(void)
{
    return memcmp(&Character[0].obj.mom, &jet_retail, sizeof(jet_retail)) == 0;
}

/* Frames from a standstill to 90 % of the stick's speed, or from it to half with nothing held. */
static int jet_frames(bool stop)
{
    float full = GyroMoveInfo.WALKSPEED;
    struct nuvec_s v = { stop ? full : 0.0f, 0.0f, 0.0f };
    NuVecRotateY(&Character[0].obj.mom, &v, best_railangle);
    int frames = 0;
    while ((stop ? jet_xz() > full * 0.5f : jet_xz() < full * 0.9f) && frames < 2000) {
        jet_frame(0, stop ? 0.0f : 1.0f, 0.0f);
        frames++;
    }
    return frames;
}

static void jet_flight(void)
{
    NwProfile retail = { .movement = NW_MOVEMENT_RETAIL }, neutral = retail, quick = JET_ONLY(control);
    NwProfile fast = JET_ONLY(speed), all = { .movement = NW_MOVEMENT_NHANCED };
    NwJetpackMovement *n = &neutral.movement.jetpack;
    n->control = n->speed = true;
    n->accel = n->stop = n->side_speed = n->climb_speed = n->forward_speed = 100;
    quick.movement.jetpack.accel = 300;
    quick.movement.jetpack.stop = 600;
    fast.movement.jetpack.side_speed = 150;
    fast.movement.jetpack.climb_speed = fast.movement.jetpack.forward_speed = 200;
    static const struct {
        u32 buttons;
        float dx, dz;
        int frames;
    } script[] = {
        { 0x40, 0.0f, 0.0f, 40 }, { 0x40, 0.7f, -0.5f, 30 }, { 0, 0.0f, 0.0f, 20 }, { 0x20, 0.0f, 0.0f, 40 },
        { 0x20, -0.3f, 0.9f, 30 }, { 0x60, 1.0f, 0.0f, 10 }, { 0, 0.0f, 0.0f, 30 },
    };
    static struct {
        struct nuvec_s mom;
        u16 hdg;
        u8 tap;
    } trace[2][200];
    float secs[2][2];
    int level = Level;
    for (int hz = 50; hz <= 60; hz += 10) {
        /* Every value at 100 % flies retail's flight; the game's own float helpers round a hair differently. */
        memset(trace, 0, sizeof(trace));
        for (int k = 0; k < 2; k++) {
            jet_at(hz, k ? &neutral : &retail);
            int f = 0;
            for (size_t s = 0; s < sizeof(script) / sizeof(script[0]); s++) {
                for (int i = 0; i < script[s].frames && f < 200; i++, f++) {
                    jet_frame(script[s].buttons, script[s].dx, script[s].dz);
                    trace[k][f].mom = Character[0].obj.mom;
                    trace[k][f].hdg = Character[0].obj.hdg;
                    trace[k][f].tap = Character[0].tap;
                }
            }
            CHECK(f == 200);
        }
        bool same = true;
        for (int i = 0; i < 200; i++) {
            const struct nuvec_s *a = &trace[0][i].mom, *b = &trace[1][i].mom;
            same = same && fabsf(a->x - b->x) <= 1e-7f && fabsf(a->y - b->y) <= 1e-7f &&
                   fabsf(a->z - b->z) <= 1e-7f && trace[0][i].hdg == trace[1][i].hdg &&
                   trace[0][i].tap == trace[1][i].tap;
        }
        CHECK(same);

        /* 300 % reaches the stick's speed in a third of the frames, 600 % stops in a sixth. */
        jet_at(hz, &retail);
        int rise = jet_frames(false), fall = jet_frames(true);
        jet_at(hz, &quick);
        int quick_rise = jet_frames(false), quick_fall = jet_frames(true);
        CHECK(abs(quick_rise * 3 - rise) <= 3 && abs(quick_fall * 6 - fall) <= 6);
        secs[hz == 60][0] = rise / (float)hz;
        secs[hz == 60][1] = quick_fall / (float)hz;

        jet_at(hz, &fast);
        for (int i = 0; i < 1500; i++) {
            jet_frame(0, 1.0f, -1.0f);
        }
        CHECK(near(jet_xz(), GyroMoveInfo.WALKSPEED * 1.5f, 1e-3f) &&
              near(Character[0].obj.mom.y, GyroMoveInfo.WALKSPEED * 2.0f, 1e-3f));
        jet_at(hz, &fast);
        for (int i = 0; i < 1500; i++) {
            jet_frame(0x40, 0.0f, 0.0f);
        }
        CHECK(near(jet_xz(), GyroMoveInfo.RUNSPEED * 2.0f, 1e-3f) && Character[0].obj.mom.y == 0.0f);

        /* Retail's step: the PS2 profile, Ice Station's start, off the rail, dead, another vehicle. */
        jet_at(hz, &all);
        jet_frame(0, 1.0f, 0.0f);
        CHECK(!jet_unchanged());
        jet_at(hz, &retail);
        jet_frame(0, 1.0f, 0.0f);
        CHECK(jet_unchanged());
        jet_at(hz, &all);
        Level = 0x1D;
        GameTimer.frame = 10;
        jet_frame(0, 1.0f, 0.0f);
        CHECK(jet_unchanged());
        jet_at(hz, &all);
        best_cRPos = NULL;
        jet_frame(0, 1.0f, 0.0f);
        CHECK(jet_unchanged());
        jet_at(hz, &all);
        Character[0].obj.dead = 1;
        jet_frame(0, 1.0f, 0.0f);
        CHECK(jet_unchanged());
        jet_at(hz, &all);
        Character[0].obj.vehicle = 0x20;
        jet_frame(0, 1.0f, 0.0f);
        CHECK(jet_unchanged());

        /* A speed that is not retail's step this frame, and another object's, stay as they are. */
        jet_at(hz, &all);
        nw_jetpack_before(&Character[0], &jet_pad);
        struct nuvec_s other = { 0.1f, 0.2f, 0.3f };
        nw_jetpack_accel(&other);
        Character[0].obj.mom = (struct nuvec_s){ 0.5f, 0.0f, 0.0f };
        nw_jetpack_accel(&Character[0].obj.mom);
        CHECK(other.x == 0.1f && other.y == 0.2f && other.z == 0.3f && Character[0].obj.mom.x == 0.5f);
        nw_jetpack_after(&Character[0]);
    }
    CHECK(fabsf(secs[0][0] - secs[1][0]) <= 1.0f / 50.0f && fabsf(secs[0][1] - secs[1][1]) <= 1.0f / 50.0f);
    best_cRPos = NULL;
    Level = level;
    nw_profile_apply(&retail);
}

/* Frames from turning round until the stick answers again, and the share of the turn still to go. */
static int jet_turned(float *left)
{
    jet_frame(0x20, 0.0f, 0.0f);
    int frames = 1;
    while (Character[0].tap != 0 && frames < 100) {
        jet_frame(0, 0.0f, 0.0f);
        frames++;
    }
    *left = abs((s16)(u16)(Character[0].obj.thdg - Character[0].obj.hdg)) / 32768.0f;
    return frames;
}

static void jet_turn(void)
{
    NwProfile retail = { .movement = NW_MOVEMENT_RETAIL }, quick = JET_ONLY(turn), slow = JET_ONLY(turn);
    slow.movement.jetpack.turn_lock = 100;
    int level = Level;
    for (int hz = 50; hz <= 60; hz += 10) {
        float left, quick_left;
        jet_at(hz, &retail);
        CHECK(jet_turned(&left) == NW_HZ(0x19, 0x1E) && Character[0].obj.direction == 1 && left > 0.1f);
        jet_at(hz, &quick);
        int frames = jet_turned(&quick_left);
        CHECK(frames == (int)lroundf(0.3f * NW_HZ(0x19, 0x1E)) && quick_left <= left * 1.05f + 0.01f);

        /* 100 % is retail's turn, heading and all. */
        u16 hdg[40];
        u8 tap[40];
        jet_at(hz, &retail);
        for (int i = 0; i < 40; i++) {
            jet_frame(i == 0 ? 0x20 : 0, 0.0f, 0.0f);
            hdg[i] = Character[0].obj.hdg;
            tap[i] = Character[0].tap;
        }
        jet_at(hz, &slow);
        bool same = true;
        for (int i = 0; i < 40; i++) {
            jet_frame(i == 0 ? 0x20 : 0, 0.0f, 0.0f);
            same = same && hdg[i] == Character[0].obj.hdg && tap[i] == Character[0].tap;
        }
        CHECK(same);
    }
    best_cRPos = NULL;
    Level = level;
    nw_profile_apply(&retail);
}

static void jet_crate(int i, float y, int type)
{
    struct cratecube_s *c = &Crate[i];
    memset(c, 0, sizeof(*c));
    c->on = 1;
    c->pos.y = c->oldy = y;
    c->type1 = c->type2 = (signed char)type;
    c->newtype = c->subtype = -1;
    c->flags = 0x400; /* no fruit */
}

/* Crash's hitbox from 0 to 1 at x beside the crate's corner; true when the rotor broke the crate at y. */
static bool jet_rotor_at(const NwProfile *p, float x, float y, int type, int crates)
{
    jet_at(50, p);
    struct obj_s *jet = &Character[0].obj;
    jet->pos = (struct nuvec_s){ x, 0.0f, 0.25f };
    jet->top = jet->SCALE = 1.0f;
    jet->RADIUS = 0.2f;
    CRATEGROUPCOUNT = 1;
    CrateGroup[0] = (struct crategroup_s){ .nCrates = (short)crates, .minclip = { -1.0f, -1.0f, -1.0f },
                                           .maxclip = { 1.0f, 3.0f, 1.0f } };
    jet_crate(0, y, type);
    jet_crate(1, y + 0.5f, 1);
    nw_jetpack_rotor(jet);
    return !Crate[0].on;
}

static void jet_rotor(void)
{
    NwProfile retail = { .movement = NW_MOVEMENT_RETAIL }, on = JET_ONLY(rotor), reach = on;
    reach.movement.jetpack.rotor_reach = 20;
    struct creature_s *was = player;
    struct crategroup_s group = CrateGroup[0];
    struct cratecube_s crates[2] = { Crate[0], Crate[1] };
    s32 count = CRATEGROUPCOUNT, part = level_part_2, tt = TimeTrial;
    int level = Level;
    player = &Character[0];
    level_part_2 = TimeTrial = 0;

    /* Above his middle and up to his top: broken, the crate on it hops. */
    CHECK(jet_rotor_at(&on, 0.25f, 0.8f, 1, 2) && Crate[1].on && Crate[1].mom == CRATEHOPSPEED);
    CHECK(jet_rotor_at(&on, 0.25f, 0.51f, 1, 1) && jet_rotor_at(&on, 0.25f, 1.0f, 1, 1));
    CHECK(!jet_rotor_at(&on, 0.25f, 0.5f, 1, 1) && !jet_rotor_at(&on, 0.25f, -0.6f, 1, 1));
    CHECK(!jet_rotor_at(&on, 0.25f, 1.1f, 1, 1) && jet_rotor_at(&reach, 0.25f, 1.1f, 1, 1) &&
          !jet_rotor_at(&reach, 0.25f, 1.3f, 1, 1));
    /* The crate spans 0 to 0.5 across, his radius 0.2. */
    CHECK(jet_rotor_at(&on, 0.69f, 0.8f, 1, 1) && !jet_rotor_at(&on, 0.71f, 0.8f, 1, 1));
    /* TNT, Nitro, iron and belly-flop-only crates stay. */
    CHECK(!jet_rotor_at(&on, 0.25f, 0.8f, 9, 1) && !jet_rotor_at(&on, 0.25f, 0.8f, 0x10, 1));
    CHECK(!jet_rotor_at(&on, 0.25f, 0.8f, 0xF, 1) && !jet_rotor_at(&on, 0.25f, 0.8f, 0x13, 1));
    CHECK(!jet_rotor_at(&retail, 0.25f, 0.8f, 1, 1));

    jet_rotor_at(&on, 0.25f, 2.0f, 1, 1);
    Crate[0].pos.y = 0.8f;
    Character[0].obj.vehicle = -1;
    nw_jetpack_rotor(&Character[0].obj);
    CHECK(Crate[0].on);
    Character[0].obj.vehicle = 0x3B;
    level_part_2 = 1;
    nw_jetpack_rotor(&Character[0].obj);
    CHECK(Crate[0].on);
    level_part_2 = 0;
    Crate[0].appeared = 1;
    nw_jetpack_rotor(&Character[0].obj);
    CHECK(Crate[0].on);
    Crate[0].appeared = 0;
    nw_jetpack_rotor(&Character[0].obj);
    CHECK(!Crate[0].on);

    player = was;
    CrateGroup[0] = group;
    Crate[0] = crates[0];
    Crate[1] = crates[1];
    CRATEGROUPCOUNT = count;
    level_part_2 = part;
    TimeTrial = tt;
    best_cRPos = NULL;
    Level = level;
    nw_profile_apply(&retail);
}

/* The boot applies on the main thread, which rounds to nearest; the game thread rounds toward zero (port/game.c). */
static void tweak_fpu(bool game)
{
#if defined(__x86_64__) || defined(_M_X64)
    static unsigned boot;
    static bool saved;
    if (!saved) {
        boot = _mm_getcsr();
        saved = true;
    }
    _mm_setcsr(game ? boot | 0xE040 : boot);
#else
    (void)game;
#endif
}

#define TWEAK_SW(f, ...) p->f = true;
#define TWEAK_VAL(f, label, def, lo, hi, ...) p->f = pct < (lo) ? (lo) : pct > (hi) ? (hi) : pct;
#define TWEAK_PART(part, LIST) \
    do { \
        __typeof__(m->part) *p = &m->part; \
        LIST(TWEAK_SW, TWEAK_SW, TWEAK_VAL) \
    } while (0)

/* Every switch on and every value at pct, clamped to its range. */
static NwProfile tweak_profile(int pct)
{
    NwProfile prof = { .movement = NW_MOVEMENT_NHANCED };
    NwMovement *m = &prof.movement;
    m->monkey_bar_speed = pct < 100 ? 100 : pct > 500 ? 500 : pct;
    TWEAK_PART(crash, NW_CRASH_MOVEMENT);
    TWEAK_PART(coco, NW_COCO_MOVEMENT);
    TWEAK_PART(mech, NW_MECH_MOVEMENT);
    TWEAK_PART(submarine, NW_SUB_MOVEMENT);
    TWEAK_PART(jeep, NW_JEEP_MOVEMENT);
    TWEAK_PART(atlasphere, NW_ATLAS_MOVEMENT);
    TWEAK_PART(firefly, NW_FIREFLY_MOVEMENT);
    TWEAK_PART(plane, NW_PLANE_MOVEMENT);
    TWEAK_PART(spacefighter, NW_SPACE_MOVEMENT);
    TWEAK_PART(time_trial, NW_TT_MOVEMENT);
    TWEAK_PART(jetpack, NW_JETPACK_MOVEMENT);
    return prof;
}

/* Every tweak follows changes made in game after any boot profile, and Retail puts it back. */
static void tweaks(void)
{
    const NwProfile retail = { 0 };
    static const int pcts[] = { 101, 103, 106, 107, 111, 117, 123, 133, 141, 150, 163, 177, 199, 233, 287, 333, 401, 499 };
    const int n = (int)(sizeof(pcts) / sizeof(pcts[0]));
    int count = 0;
    bool moved[64] = { false };
    for (int hz = 50; hz <= 60; hz += 10) {
        for (int i = 0; i < n; i++) {
            nw_hz_set(hz);
            tweak_fpu(false);
            nw_profile_apply(&retail);
            for (const NwTweak *t = nw_tweaks(); t; t = t->next) {
                *t->field = t->retail;
            }
            nw_profile_apply(&retail);
            NwProfile boot = tweak_profile(pcts[i]), later = tweak_profile(pcts[(i + 1) % n]);
            nw_profile_apply(&boot);
            tweak_fpu(true);
            nw_profile_request(&later);
            nw_gameplay_swap();
            count = 0;
            for (const NwTweak *t = nw_tweaks(); t; t = t->next, count++) {
                if (*t->field != t->written) {
                    fprintf(stderr, "%d Hz, %d %% then %d %%: %s holds %.9g, not %.9g\n", hz, pcts[i],
                            pcts[(i + 1) % n], t->name, *t->field, t->written);
                }
                CHECK(*t->field == t->written);
                if (count < 64 && *t->field != t->retail) {
                    moved[count] = true;
                }
            }
            nw_profile_request(&retail);
            nw_gameplay_swap();
            for (const NwTweak *t = nw_tweaks(); t; t = t->next) {
                if (*t->field != t->retail) {
                    fprintf(stderr, "%d Hz, %d %%: Retail left %s at %.9g, retail %.9g\n", hz, pcts[i], t->name,
                            *t->field, t->retail);
                }
                CHECK(*t->field == t->retail);
            }
            tweak_fpu(false);
        }
    }
    /* Every tweak took a value of its own at least once. */
    bool all = count >= 16 && count <= 64;
    for (int k = 0; k < count && k < 64; k++) {
        all = all && moved[k];
    }
    CHECK(all);

    /* A value retail changed itself stays until it holds what was written last again. */
    for (const NwTweak *t = nw_tweaks(); t; t = t->next) {
        *t->field = t->retail + 1.0f;
    }
    NwProfile on = tweak_profile(150);
    nw_profile_apply(&on);
    bool kept = true;
    for (const NwTweak *t = nw_tweaks(); t; t = t->next) {
        kept = kept && *t->field == t->retail + 1.0f;
        *t->field = t->written;
    }
    CHECK(kept);
    nw_profile_apply(&retail);
    bool back = true;
    for (const NwTweak *t = nw_tweaks(); t; t = t->next) {
        back = back && *t->field == t->retail;
    }
    CHECK(back);
}

static void presence_snapshot(void)
{
    s32 level = Level;
    char *name = LevelName[4][0], *room = HubName[2][0], *warp = tWARPROOM[0];
    struct ldata_s ldata = LData[4];
    u16 flags = Game.level[4].flags;
    NwPresenceSnap s;
    nw_presence_poll(&s);
    CHECK(!s.valid);

    Level = 4;
    Hub = 2;
    Cursor.menu = 19;
    LevelName[4][0] = "COMPACTOR\nREACTOR";
    HubName[2][0] = "FIRE";
    tWARPROOM[0] = NULL;
    LData[4].flags = 2;
    Game.level[4].flags = 0x48;
    Game.percent = 42;
    nw_presence_swap();
    nw_presence_poll(&s);
    CHECK(s.valid && s.level == 4 && s.hub == 2 && s.menu == 19);
    CHECK(s.level_flags == 2 && s.collected == 0x48 && s.percent == 42);
    CHECK(strcmp(s.level_name, "COMPACTORREACTOR") == 0 && strcmp(s.room_name, "FIRE") == 0 && !s.warp_room[0]);

    Level = 44;
    Hub = 6;
    nw_presence_swap();
    nw_presence_poll(&s);
    CHECK(s.level == 44 && !s.level_name[0] && !s.room_name[0] && s.level_flags == 0 && s.collected == 0);

    Level = level;
    Hub = -1;
    Cursor.menu = -1;
    LevelName[4][0] = name;
    HubName[2][0] = room;
    tWARPROOM[0] = warp;
    LData[4] = ldata;
    Game.level[4].flags = flags;
    Game.percent = 0;
}

extern const unsigned char nw_hubgem_toml[];
extern const size_t nw_hubgem_toml_size;
extern s32 cutmovie, Demo, GameMode, Paused, new_level, new_mode, editor_active, PLAYERCOUNT, last_level;
extern u16 new_lev_flags;
extern f32 tumble_time, tumble_duration;

static bool hub_gem_variant(const char *from, const char *to)
{
    static char text[4096], out[4096];
    size_t n = nw_hubgem_toml_size < sizeof(text) - 1 ? nw_hubgem_toml_size : sizeof(text) - 1;
    memcpy(text, nw_hubgem_toml, n);
    text[n] = '\0';
    char *at = strstr(text, from);
    CHECK(at != NULL);
    if (!at) {
        return true;
    }
    snprintf(out, sizeof(out), "%.*s%s%s", (int)(at - text), text, to, at + strlen(from));
    NwHubGemData d;
    return nw_hubgem_parse(&d, out, strlen(out));
}

static void hub_gem(void)
{
    const NwHubGemData *d = nw_hubgem_data();
    CHECK(d != NULL);
    if (!d) {
        return;
    }
    CHECK(d->level == 7 && d->flag == 0x100 && d->place_level == 0x25 && d->seen_bit == 0);
    CHECK(d->file[0] && d->object[0] && d->buffer_kb >= 9216);
    float dx = d->cam_pos[0] - d->pos[0], dy = d->cam_pos[1] - d->pos[1], dz = d->cam_pos[2] - d->pos[2];
    CHECK(dx * dx + dy * dy + dz * dz < 13.0f * 13.0f);
    CHECK(d->appear >= d->blend_in && d->hold > 0.0f);
    CHECK(d->text[0] && d->text_range > 0.0f && d->text_scale > 0.0f);
    CHECK(hub_gem_variant("seen_bit = 0", "seen_bit = 7"));
    CHECK(!hub_gem_variant("seen_bit = 0", "seen_bit = 8"));
    CHECK(!hub_gem_variant("buffer_kb = 12288", "buffer_kb = 'x'"));
    CHECK(!hub_gem_variant("level = 7", "level = 40"));
    CHECK(!hub_gem_variant("hide_hud = true", ""));

    s32 level = Level, mode = GameMode, menu = Cursor.menu, count = PLAYERCOUNT, fade = fadeval, last = last_level;
    u32 frame = GameTimer.frame;
    struct creature_s *was = player;
    char pad = Game.level[d->level].pad1;
    u32 cutbits = Game.cutbits;
    u16 flags = Game.level[d->level].flags;
    static struct creature_s crash;
    memset(&crash, 0, sizeof(crash));
    crash.obj.pos.y = d->pos[1];
    crash.obj.pos.z = 2.0f;
    crash.obj.ground = 1;
    player = &crash;
    nw_profile_apply(&(NwProfile){ .hub_gem = true });
    Level = d->place_level;
    cutmovie = new_level = new_mode = -1;
    Demo = GameMode = Paused = editor_active = fadeval = 0;
    Cursor.menu = -1;
    new_lev_flags = 0;
    tumble_time = tumble_duration = 0.0f;
    PLAYERCOUNT = 1;
    GameTimer.frame = 100;
    last_level = -1;
    CHECK(nw_hubgem_idle(d));
    Game.level[d->level].flags = 0;
    Game.level[d->level].pad1 = 0;
    CHECK(!nw_hubgem_due(d));
    last_level = d->level;
    new_lev_flags = (u16)d->flag;
    CHECK(nw_hubgem_due(d) && nw_hubgem_idle(d));
    new_lev_flags = 0;
    last_level = -1;
    Game.level[d->level].flags = (u16)d->flag;
    CHECK(nw_hubgem_owned(d) && !nw_hubgem_seen(d) && nw_hubgem_due(d));
    Game.cutbits = 0xFFFFFFFFu;
    CHECK(!nw_hubgem_seen(d));
    Game.level[d->level].pad1 = (char)(1 << d->seen_bit);
    CHECK(nw_hubgem_seen(d) && !nw_hubgem_due(d));
    Paused = 1;
    CHECK(!nw_hubgem_idle(d));
    Paused = 0;
    Cursor.menu = 3;
    CHECK(!nw_hubgem_idle(d));
    Cursor.menu = -1;
    GameTimer.frame = 10;
    CHECK(!nw_hubgem_idle(d));
    GameTimer.frame = 100;
    tumble_duration = 1.0f;
    CHECK(!nw_hubgem_idle(d));
    tumble_duration = 0.0f;
    crash.obj.pos.x = d->pos[0];
    crash.obj.pos.z = d->pos[2];
    CHECK(!nw_hubgem_idle(d));
    crash.obj.pos.x = 0.0f;
    crash.obj.pos.z = 2.0f;
    crash.obj.ground = 0;
    CHECK(!nw_hubgem_idle(d));
    crash.obj.ground = 1;
    Level = 0;
    CHECK(!nw_hubgem_idle(d));
    Level = d->place_level;
    CHECK(nw_hubgem_idle(d));
    nw_profile_apply(&(NwProfile){ 0 });
    CHECK(!nw_hubgem_idle(d));

    int x, y;
    nw_hubgem_aim((const float[3]){ 0.0f, 0.0f, 0.0f }, (const float[3]){ 1.0f, 0.0f, 1.0f }, &x, &y);
    CHECK(x == 0 && y == (NuAtan2D(1.0f, 1.0f) & 0xFFFF) && abs(y - 0x2000) <= 2);
    nw_hubgem_aim((const float[3]){ 0.0f, 1.0f, 0.0f }, (const float[3]){ 0.0f, 0.0f, 1.0f }, &x, &y);
    CHECK(x == (-NuAtan2D(-1.0f, 1.0f) & 0xFFFF) && x != 0 && y == 0);

    Level = level;
    GameMode = mode;
    Cursor.menu = (signed char)menu;
    PLAYERCOUNT = count;
    fadeval = fade;
    last_level = last;
    GameTimer.frame = frame;
    player = was;
    Game.level[d->level].pad1 = pad;
    Game.cutbits = cutbits;
    Game.level[d->level].flags = flags;
}

extern s32 InvincibilityCHEAT;
extern u16 plr_items;
s32 HubFromLevel(s32 level);

static void cheats(void)
{
    struct game_s game = Game;
    s32 level = Level, last = last_level;
    int rooms[5], n = 0, boss = -1, secret = -1;
    for (int l = 0; l < NW_CHEATS_LEVELS; l++) {
        int room = HubFromLevel(l);
        if (room == 0 && (LData[l].flags & 2)) {
            boss = l;
        } else if (room == 0 && n < 5) {
            rooms[n++] = l;
        } else if (room == 5) {
            secret = l;
        }
    }
    CHECK(n == 5 && boss >= 0 && secret >= 0);

    NwCheatsView v;
    memset(&Game, 0, sizeof(Game));
    Game.hub[0].flags = 1;
    Level = 0x25;
    last_level = -1;
    new_lev_flags = 0;
    plr_items = 0;
    nw_cheats_swap();
    nw_cheats_view(&v);
    CHECK(v.valid && v.level == -1 && !v.invincible && v.powers == 0);
    CHECK(v.items[boss] == NW_CHEAT_BOSS &&
          v.items[secret] == (NW_CHEAT_RELIC | NW_CHEAT_CRATE_GEM | NW_CHEAT_BONUS_GEM));
    CHECK(v.items[7] == (NW_CHEAT_RELIC | NW_CHEAT_CRYSTAL | NW_CHEAT_CRATE_GEM | NW_CHEAT_BLUE_GEM));
    int crystals = 0, gems = 0, relics = 0, bosses = 0;
    for (int l = 0; l < NW_CHEATS_LEVELS; l++) {
        crystals += (v.items[l] & NW_CHEAT_CRYSTAL) != 0;
        relics += (v.items[l] & NW_CHEAT_RELIC) != 0;
        bosses += (v.items[l] & NW_CHEAT_BOSS) != 0;
        for (unsigned bit = NW_CHEAT_CRATE_GEM; bit <= NW_CHEAT_PURPLE_GEM; bit <<= 1) {
            gems += (v.items[l] & bit) != 0;
        }
    }
    CHECK(crystals == 25 && gems == 46 && relics == 30 && bosses == 5);

    nw_cheats_invincible(true);
    nw_cheats_powers(0x3F, 0x22);
    nw_cheats_swap();
    CHECK(InvincibilityCHEAT == 1 && Game.powerbits == 0x22);
    nw_cheats_powers(0x20, 0);
    nw_cheats_swap();
    nw_cheats_view(&v);
    CHECK(Game.powerbits == 2 && v.powers == 2 && v.invincible);

    for (int i = 0; i < 5; i++) {
        nw_cheats_level(rooms[i], NW_CHEAT_CRYSTAL, NW_CHEAT_CRYSTAL);
    }
    nw_cheats_swap();
    CHECK(Game.crystals == 5 && Game.hub[0].crystals == 5 && Game.hub[0].flags == 3 && Game.percent == 5);
    nw_cheats_level(rooms[2], NW_CHEAT_CRYSTAL | NW_CHEAT_RELIC, NW_CHEAT_GOLD);
    nw_cheats_swap();
    CHECK(Game.hub[0].crystals == 4 && Game.hub[0].flags == 1 && Game.relics == 1);
    CHECK(Game.level[rooms[2]].flags == NW_CHEAT_GOLD);
    nw_cheats_level(rooms[1], NW_CHEAT_BOSS, NW_CHEAT_BOSS);
    nw_cheats_swap();
    CHECK(!(Game.level[rooms[1]].flags & NW_CHEAT_BOSS));

    nw_cheats_level(boss, NW_CHEAT_BOSS, NW_CHEAT_BOSS);
    nw_cheats_swap();
    CHECK(Game.hub[0].flags == 7 && (Game.hub[1].flags & 1) && Game.level[boss].flags == NW_CHEAT_BOSS);
    nw_cheats_level(boss, NW_CHEAT_BOSS, 0);
    nw_cheats_swap();
    CHECK(Game.hub[0].flags == 1 && (Game.hub[1].flags & 1) && Game.level[boss].flags == 0);

    Level = rooms[2];
    new_lev_flags = NW_CHEAT_CRYSTAL;
    Game.hub[0].crystals = 5;
    Game.hub[0].flags |= 2;
    nw_cheats_swap();
    nw_cheats_view(&v);
    CHECK(v.level == rooms[2] && v.flags[rooms[2]] == (NW_CHEAT_CRYSTAL | NW_CHEAT_GOLD));
    nw_cheats_level(rooms[3], NW_CHEAT_CRATE_GEM, NW_CHEAT_CRATE_GEM);
    nw_cheats_swap();
    CHECK(Game.hub[0].crystals == 5 && (Game.hub[0].flags & 2) && Game.gems == 1);
    nw_cheats_level(rooms[2], NW_CHEAT_CRYSTAL, 0);
    nw_cheats_swap();
    CHECK(new_lev_flags == 0 && Game.hub[0].crystals == 4 && !(Game.hub[0].flags & 2));

    plr_items = 0x11;
    nw_cheats_level(rooms[2], NW_CHEAT_CRYSTAL, NW_CHEAT_CRYSTAL);
    nw_cheats_swap();
    CHECK(plr_items == 0x10 && Game.hub[0].crystals == 5 && (Game.hub[0].flags & 2));

    Demo = 1;
    nw_cheats_powers(0x3F, 0x3F);
    nw_cheats_swap();
    nw_cheats_view(&v);
    CHECK(!v.valid && Game.powerbits == 2);
    Demo = 0;
    nw_cheats_swap();
    CHECK(Game.powerbits == 2);

    Game = game;
    Level = level;
    last_level = last;
    new_lev_flags = 0;
    plr_items = 0;
    InvincibilityCHEAT = 0;
}

extern s32 gamecut, gamecut_newlevel, gamecut_hack, last_hub;
void GetSpaceCut(s32 last, s32 next);

static bool boss_cut_plays(u16 before, u16 after, s32 last)
{
    Level = 0x15;
    new_level = 0x25;
    new_lev_flags = after;
    nw_boss_cut_finish(before);
    new_lev_flags = 0;
    GetSpaceCut(last, 0x25);
    CHECK(new_lev_flags == 0);
    return gamecut == 5 && new_level == 0x28 && gamecut_newlevel == 0x25;
}

static bool boss_cut_lands_on_pad(void)
{
    struct nuvec_s pos;
    Level = 0x25;
    GameMode = 1;
    gamecut_hack = 1;
    last_level = 0x28;
    last_hub = -1;
    new_lev_flags = 0;
    PlayerStartPos(&Character[0], &pos);
    CHECK(GameMode == 1 && gamecut_hack == 0);
    return last_level == 0x15 && last_hub == 0;
}

static void boss_cut(void)
{
    struct game_s game = Game;
    NwProfile profile = nw_profile;
    s32 level = Level, demo = Demo, next = new_level, cut = gamecut, cut_next = gamecut_newlevel;
    s32 mode = GameMode, last = last_level, hub = last_hub;
    signed char boss_hub = LData[0x15].hub;

    Demo = 0;
    Game.cutbits = 0;
    nw_profile.first_boss_cut = false;
    CHECK(!boss_cut_plays(0x800, 0, 0x15) && gamecut == -1 && new_level == 0x25 && Game.cutbits == 0);
    nw_profile.first_boss_cut = true;
    CHECK(boss_cut_plays(0x800, 0, 0x15) && Game.cutbits == 0x20);
    CHECK(!boss_cut_plays(0x800, 0, 0x15) && gamecut == -1);
    Game.cutbits = 0;
    CHECK(!boss_cut_plays(0, 0, 0x15));
    CHECK(!boss_cut_plays(0x800, 0x800, 0x15));
    CHECK(!boss_cut_plays(0x800, 0, 0x28));
    GetSpaceCut(0x15, 0x25);
    CHECK(gamecut == -1 && Game.cutbits == 0);
    LData[0x15].hub = 0;
    nw_profile.first_boss_cut = false;
    CHECK(!boss_cut_lands_on_pad() && last_level == -1 && last_hub == -1);
    nw_profile.first_boss_cut = true;
    CHECK(boss_cut_lands_on_pad());
    GameMode = 0;
    gamecut_hack = 0;
    last_level = 0x15;
    last_hub = 0;
    PlayerStartPos(&Character[0], &(struct nuvec_s){ 0 });
    CHECK(GameMode == 0 && last_level == 0x15 && last_hub == 0);

    LData[0x15].hub = boss_hub;
    GameMode = mode;
    last_level = last;
    last_hub = hub;
    Game = game;
    nw_profile = profile;
    Level = level;
    Demo = demo;
    new_level = next;
    gamecut = cut;
    gamecut_newlevel = cut_next;
}

static void vehicle_hints_once(void)
{
    struct cursor_s cursor = Cursor;
    struct creature_s crash = Character[0], *who = player;
    struct game_s game = Game;
    NwProfile profile = nw_profile;
    s32 count = PLAYERCOUNT, control = VEHICLECONTROL;
    f32 time = vtog_time, duration = vtog_duration;
    nw_hz_set(50);
    nw_profile_apply(&(NwProfile){ .vehicle_hints = true });
    memset(&Game.hub[0], 0, sizeof(Game.hub[0]));
    memset(&Character[0], 0, sizeof(Character[0]));
    player = &Character[0];
    PLAYERCOUNT = 1;
    VEHICLECONTROL = 1;
    vtog_time = vtog_duration = 1.0f;
    Cursor.menu = -1;
    Game.language = 0;

    Character[0].obj.vehicle = 0x6B;
    nw_vehicle_hints_reset();
    for (int i = 1; i < 8 * 50; i++) {
        nw_vehicle_hints_draw();
    }
    CHECK(Game.hub[0].pad1 == 0);
    nw_vehicle_hints_draw();
    CHECK(Game.hub[0].pad1 == 1 && Game.hub[0].pad2 == 0);

    Character[0].obj.vehicle = 0x36;
    nw_vehicle_hints_reset();
    for (int i = 0; i < 8 * 50; i++) {
        nw_vehicle_hints_draw();
    }
    CHECK(Game.hub[0].pad1 == 1 && Game.hub[0].pad2 == 2);
    Character[0].obj.vehicle = 0x6B;
    nw_vehicle_hints_reset();
    nw_vehicle_hints_draw();
    CHECK(Game.hub[0].pad1 == 1 && Game.hub[0].pad2 == 2);

    memset(&Game.hub[0], 0, sizeof(Game.hub[0]));
    nw_profile_apply(&(NwProfile){ 0 });
    nw_vehicle_hints_reset();
    for (int i = 0; i < 8 * 50; i++) {
        nw_vehicle_hints_draw();
    }
    CHECK(Game.hub[0].pad1 == 0);

    Cursor = cursor;
    Character[0] = crash;
    player = who;
    Game = game;
    nw_profile = profile;
    PLAYERCOUNT = count;
    VEHICLECONTROL = control;
    vtog_time = time;
    vtog_duration = duration;
}

struct credit_s {
    char *txt;
    short colour;
    short size;
};
extern struct credit_s Credit[], CreditLate[];
extern s32 CREDITCOUNT;
extern f32 credit_time;
void InitCredits(void);

static void tropy_credits(void)
{
    s32 count = CREDITCOUNT;
    f32 time = credit_time;

    InitCredits();
    CHECK(strcmp(CreditLate[185].txt, "N-TROPY") == 0);
    CHECK(strcmp(CreditLate[343].txt, "N. TROPY AND KAZENOMAJIN") == 0);
    CHECK(strcmp(Credit[185].txt, "N-TROPHY") == 0 && strcmp(Credit[341].txt, "N. TROPHY") == 0);
    CHECK(CREDITCOUNT == 362);

    CREDITCOUNT = count;
    credit_time = time;
}

int main(void)
{
    NuTrigInit();
    close_creature_models();
    monkey_bars(50, 0.015599999f);
    monkey_bars(60, 0.013f);
    monkey_bar_anim();
    air_indicator();
    boss_health();
    boss_pics();
    holiday();
    vehicle_hints();
    vehicle_hints_once();
    steadycam();
    jump_fall();
    jump_fall_moves();
    jump_distance();
    air_momentum();
    dash_jump();
    run_speed();
    grip();
    long_spin();
    slide();
    slide_steer();
    slide_spin();
    edge_grip();
    line_2d();
    hazard_hitboxes();
    spin_fruit();
    time_trial();
    air_jump();
    ground_slam();
    finish_top();
    space_stations();
    slice_models();
    space_clock();
    coco_jump();
    coco_double_jump();
    coco_run();
    mech_stand_jump();
    mech_shot();
    mech_aim_walk();
    mech_aim();
    mech_hitbox();
    sub_turning();
    sub_pitch();
    sub_speed();
    sub_hitbox();
    sub_weapons();
    sub_fruit();
    jeep_steer();
    jeep_speed();
    jeep_grip();
    atlasphere();
    firefly_steer();
    firefly_lock_on();
    plane_steering();
    plane_aim();
    plane_fire_rate();
    plane_bullets();
    plane_speed();
    space_steering();
    space_roll();
    space_aim();
    space_sweep();
    space_assist();
    jet_flight();
    jet_turn();
    jet_rotor();
    tweaks();
    presence_snapshot();
    hub_gem();
    cheats();
    boss_cut();
    tropy_credits();

    NwMovement m = NW_MOVEMENT_RETAIL;
    CHECK(nw_movement_profile(&(NwMovement){ 0 }) == NW_MOVEMENT_PROFILE_RETAIL);
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m.crash.run_top = 150;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_NHANCED);
    m.crash.run_top = 150;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    CHECK(nw_movement_profile(&(NwMovement){ .monkey_bar_speed = 200 }) == NW_MOVEMENT_PROFILE_CUSTOM);
    CHECK(nw_movement_profile(&(NwMovement){ .monkey_bar_speed = 350 }) == NW_MOVEMENT_PROFILE_CUSTOM);
    CHECK(nw_movement_profile(&(NwMovement){ .crash = { .jump_fall = true } }) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.coco.run_top = 150;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m.coco.grip = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.coco.run_top = 130;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.mech.aim_speed = 400;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m.mech.aim_fast = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.mech.hitbox_size = 90;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    CHECK(nw_movement_profile(&(NwMovement){ .submarine = { .turning = true } }) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.submarine.speed_top = 200;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.submarine.hitbox_size = 50;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.jeep.steer_response = 400;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.jeep.grip_speed = 500;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.jeep.steering = false;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    CHECK(nw_movement_profile(&(NwMovement){ .jeep = { .speed = true } }) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.atlasphere.guard_speed = 13;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m.atlasphere.edge_guard = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.atlasphere.coast_brake = 25;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m.atlasphere.coast_brake = 0;
    m.atlasphere.guard_push = false;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    CHECK(nw_movement_profile(&(NwMovement){ .atlasphere = { .brake = true } }) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.firefly.lock_ms = 1300;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m.firefly.steering = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.firefly.lock_tap = false;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    CHECK(nw_movement_profile(&(NwMovement){ .firefly = { .lock_on = true } }) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.plane.pitch_response = 400;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m.plane.aim = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.plane.push_dive = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.plane.fire_rate = 30;
    m.plane.flight_speed = 200;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.plane.fire = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m.plane.fire = false;
    m.plane.speed = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.spacefighter.aim_range = 88;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m.spacefighter.roll = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.spacefighter.assist_pull = 50;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m.spacefighter.assist_pull = 75;
    m.spacefighter.aim_sweep = false;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    CHECK(nw_movement_profile(&(NwMovement){ .spacefighter = { .aim = true } }) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_RETAIL;
    m.jetpack.accel = 800;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_RETAIL);
    m.jetpack.rotor = true;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);
    m = (NwMovement)NW_MOVEMENT_NHANCED;
    m.jetpack.turn_lock = 100;
    CHECK(nw_movement_profile(&m) == NW_MOVEMENT_PROFILE_CUSTOM);

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
