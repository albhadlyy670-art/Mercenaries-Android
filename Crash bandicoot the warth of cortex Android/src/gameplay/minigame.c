/* The loading screen minigame of the 9/11/2001 prototype (SLUS_202.38): MiniGameReset, MiniGame, MiniGameRender and
 * MiniGameRenderScore as they are there; retail keeps empty bodies, the mg_* tuning and BGLoad's calls.
 * Two ways to play it: the original while a level or the hub loads ([game] loading_minigame), held as long as the
 * PS2 loaded, and NuWorld's race against the clock from Crunch ([game] hub_minigame). */
#include "gameplay/minigame.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "game/gametypes.h"
#include "game/main.retail.h"
#include "gameplay/gameplay.h"
#include "nu3d/nugscn.h"
#include "nu_port.h"
#include "numath/numtx.h"
#include "numath/nurand.h"
#include "nups2/ps2ctl.h"
#include "port/level.h"

/* Retail's own, in main.c. */
struct mg_wumpa_s {
    struct nuvec_s pos;
    s32 type;
};
struct vec2_s;

/* Declared by no header. */
extern struct game_s Game;
extern struct ldata_s LData[44];
extern struct objtab_s ObjTab[201];
extern struct numtx_s numtx_identity;
extern struct nugscn_s *wumpa_scene;
extern volatile s32 bgload_complete;
extern struct nupad_s *Pad[2];
extern s32 Demo, Level, sw_hack;
extern u16 PANELWUMPAYROT;
extern f32 BONUSPANELSY, BONUSWUMPATXTSX, BONUSWUMPAOBJSX;
extern struct nunrand_s mg_rand;
extern struct nuvec_s mg_player_pos, mg_player_actpos, mg_gopos;
extern struct nuhspecial_s mg_wumpa_shapes[3];
extern struct mg_wumpa_s mg_wumpaobj[32];
extern struct numtx_s mg_wumpamtx;
extern f32 mg_spd, mg_yspd, mg_accel, mg_friction, mg_spd_rng, mg_player_rng, mg_player_y_offset, mg_player_tilt_scale;
extern f32 mg_gforce, mg_yspdscale, mg_wumpa_rng, mg_wumpa_spd, mg_wumpacore_spd;
extern f32 mg_wumpagibber, mg_scoregibber, mg_scoremaxgibber, mg_scoreoff;
extern s32 mg_player_spin, mg_player_spin_rate, mg_player_tilt;
extern s32 mg_wumpa_init, mg_wumpa_ix, mg_wumpa_issue_wait, mg_wumpa_issue_delay, mg_wumpa_issue_extra_delay;
extern s32 mg_wumpa_rand_rng, mg_wumpatot;
s32 MGCheckRng(struct vec2_s *pos);
void GameSfx(s32 sfx, struct nuvec_s *pos);
void UpdateGameSfx(void);
void AddScreenWumpa(f32 x, f32 y, f32 z, s32 n);
void UpdateScreenWumpas(void);
void ResetPanelDebris(void);
void DrawWorldToPanelWumpa(void);
s32 DrawPanel3DObject(s32 i, f32 x, f32 y, f32 z, f32 sx, f32 sy, f32 sz, s32 a1, s32 a2, s32 rot, void *scene,
                      void *special, s32 last);
void Text3D(char *txt, f32 x, f32 y, f32 z, f32 scalex, f32 scaley, f32 scalez, s32 align, s32 colour);

#define NW_MG_HUB 0x25
#define NW_MG_START 0x800
#define NW_MG_BEST_HUB 5 /* its padding holds the best: save/savecodec.h NW_SAVE_MINIGAME_BEST */
#define NW_MG_LAND_FRAMES(hz) ((hz) * 3 / 2) /* after the round, for the fruit still flying to the counter */

#define NW_MG_CLOCK 30.0f
#define NW_MG_WUMPA_TIME(stage) SDL_max(0.6f - 0.05f * (f32)(stage), 0.25f)
#define NW_MG_CORE_TIME 3.0f
#define NW_MG_STAGE_WUMPAS 25
/* Where the sides start to hold the character back: the PS2's 0.6 brakes it before the left lane (-1.44). */
#define NW_MG_RACE_RANGE 1.1f
#define NW_MG_HUB_LOAD_MS 11760 /* the hub on the PS2, from any level: 11.65-11.80 s */

/* The loader thread's run on the PS2 (bgload_complete 1 -> 0 -> 1) by level, in ms: US 1.01 on PCSX2. */
static const unsigned short nw_mg_ps2_load_ms[35] = {
    13633, 14350, 14133, 12600, 12767, 11650, 15283, 12983, 13383, 13817, 13400, 11250, 11533, 9717, 12400,
    13483, 12167, 13217, 9900, 14400, 13533, 11267, 11450, 8567, 9650, 11117, 8433, 11050, 9550, 10433,
    10967, 13150, 12917, 11633, 15933
};

typedef enum NwMgMode {
    NW_MG_NONE,
    NW_MG_ORIGINAL,
    NW_MG_RACE,
} NwMgMode;

typedef enum NwMgState {
    NW_MG_PLAY,
    NW_MG_LAND, /* the clock ran out: no fruit left to catch */
    NW_MG_DONE,
} NwMgState;

static SDL_AtomicInt nw_mg_asked;

static struct {
    NwMgMode mode;
    NwMgState state;
    bool loaded; /* BGLoadLevel finished; bgload_complete is held at 0 until the round or the PS2's load ends */
    int frames;  /* since the load started (original), in the state (race) */
    int hold;    /* original: frames the PS2 loaded this level */
    f32 clock;
    int caught;
    int stage;
} nw_mg;

static bool nw_mg_level_ok(int level)
{
    return level >= 0 && level < (int)SDL_arraysize(LData) && (u16)LData[level].character <= 1 &&
           (LData[level].flags & 0x100) && nw_level_name(level);
}

void nw_minigame_start(void)
{
    int level = nw_level_current();
    if (!nw_mg_level_ok(level)) {
        level = NW_MG_HUB;
    }
    for (int i = 0; i < (int)SDL_arraysize(LData) && !nw_mg_level_ok(level); i++) {
        level = i;
    }
    if (nw_mg_level_ok(level)) {
        SDL_SetAtomicInt(&nw_mg_asked, 1);
        nw_level_load(level);
    }
}

int nw_minigame_best(void)
{
    const struct hub_s *h = &Game.hub[NW_MG_BEST_HUB];
    return (u8)h->pad1 | (u8)h->pad2 << 8;
}

bool nw_minigame_playing(void)
{
    return nw_mg.mode == NW_MG_RACE && ((nw_mg.state == NW_MG_PLAY && mg_wumpa_init != 0) || nw_mg.state == NW_MG_LAND);
}

/* The prototype's code, NTSC: its 60.0f / 60.0f and 1.0f / 60.0f are frame rate terms, nw_hz here. It also skips
 * the hub's load (Level 0x25); NuWorld plays there too, so only the demo stays out. The race passes its own range,
 * speeds and gaps; the original passes the mg_* tuning. */

static void mg_reset(void)
{
    struct nuvec_s scale = { 0.65f, 0.65f, 0.65f };

    if (Demo != 0) {
        return;
    }
    mg_player_pos.x = 0.0f;
    mg_player_pos.y = 0.0f;
    mg_player_pos.z = 0.0f;
    mg_wumpa_shapes[0].special = NULL;
    mg_wumpa_shapes[1].special = NULL;
    mg_wumpa_shapes[2].special = NULL;
    mg_spd = 0.0f;
    mg_yspd = 0.0f;
    memset(mg_wumpaobj, 0, sizeof(mg_wumpaobj));
    mg_gopos.y = -1.0f;
    mg_wumpamtx = numtx_identity;
    NuMtxScale(&mg_wumpamtx, &scale);
    mg_wumpa_init = 0;
    mg_wumpa_ix = 0;
    NuRandSetSeed(&mg_rand, Level + 2);
    mg_wumpa_issue_wait = 0;
    mg_wumpatot = 0;
    mg_wumpagibber = 0.0f;
    mg_scoregibber = 0.0f;
    /* The old level's scene is gone with the superbuffer; the loader reads the new one. */
    wumpa_scene = NULL;
    ResetPanelDebris();
}

static void mg_steer(struct nupad_s *pad, struct nuvec_s *pos, f32 rng)
{
    s32 dx = 0;
    f32 d;

    if (pad->analogue_sticks) {
        dx = NuPs2ApplyDeadZone(pad->rdata.l_alg_x, 0x40) << 1;
        if (dx == 0 && pad->analogue_buttons) {
            dx = pad->rdata.l_algpad_r - pad->rdata.l_algpad_l;
        }
    } else {
        if (pad->paddata & 0x8000) {
            dx = -0xFF;
        }
        if (pad->paddata & 0x2000) {
            dx = 0xFF;
        }
    }
    mg_spd = (mg_spd + (f32)dx * (1.0f / 256.0f) * mg_accel) * mg_friction;
    if (mg_spd > 0.0f && mg_player_pos.x > rng) {
        d = mg_player_pos.x - rng;
        mg_spd = d > 1.0f ? mg_spd * 0.0f : mg_spd * (1.0f - d);
    }
    if (mg_spd < 0.0f && mg_player_pos.x < -rng) {
        d = mg_player_pos.x + rng;
        mg_spd = d < -1.0f ? mg_spd * 0.0f : d * mg_spd + mg_spd;
    }
    mg_spd = mg_spd < -mg_spd_rng ? -mg_spd_rng : mg_spd > mg_spd_rng ? mg_spd_rng : mg_spd;
    mg_player_tilt = (s32)(mg_spd * mg_player_tilt_scale);
    mg_player_pos.x += mg_spd * 60.0f / (f32)nw_hz;

    /* X climbs (by its pressure on a pad that has it), the pull takes the character back down. */
    if (pos == NULL) {
        mg_yspd = 0.0f;
    } else {
        if (pad->analogue_buttons) {
            mg_yspd = (f32)pad->rdata.r_algpad_d * mg_yspdscale;
        } else if (pad->paddata & 0x40) {
            mg_yspd = mg_yspdscale * 255.0f;
        } else {
            mg_yspd = 0.0f;
        }
        d = mg_player_pos.y + mg_yspd;
        mg_player_pos.y = d - d * mg_gforce;
    }
    mg_gopos.y += 0.2f;
}

/* core: a core when NuRand & 15 is below it (5 on the PS2). */
static void mg_issue(s32 delay, s32 extra_delay, s32 core)
{
    struct mg_wumpa_s *w;
    s64 r;

    if (--mg_wumpa_issue_wait > 0) {
        return;
    }
    w = &mg_wumpaobj[mg_wumpa_ix];
    /* A core comes anywhere across; fruit comes in four lanes. */
    w->type = (s32)(NuRand(&mg_rand) & 0xF) < core ? 2 : 1;
    r = w->type == 2 ? NuRand(&mg_rand) : NuRand(&mg_rand) * 4;
    w->pos.x = ((f32)(r % mg_wumpa_rand_rng) - (f32)(mg_wumpa_rand_rng >> 1)) * mg_wumpa_rng;
    w->pos.y = -2.0f;
    mg_wumpa_issue_wait = delay + (s32)(NuRand(&mg_rand) % extra_delay);
    if (++mg_wumpa_ix >= 32) {
        mg_wumpa_ix = 0;
    }
}

static void mg_update(struct nuvec_s *pos, f32 rng, bool issue, s32 delay, s32 extra_delay, s32 core)
{
    struct nupad_s *pad;

    if (Demo != 0) {
        return;
    }
    pad = Pad[0];
    if (wumpa_scene != NULL && mg_wumpa_init == 0) {
        NuSpecialFind(wumpa_scene, &mg_wumpa_shapes[1], "wumpa");
        NuSpecialFind(wumpa_scene, &ObjTab[0].obj, ObjTab[0].name);
        NuSpecialFind(wumpa_scene, &mg_wumpa_shapes[2], "wumpa_core");
        mg_wumpa_init = 1;
        mg_gopos.y = -2.0f;
    }
    if (pad != NULL && NuPs2ReadPad(pad)) {
        mg_steer(pad, pos, rng);
    }
    if (mg_wumpa_init != 0 && pos != NULL && issue) {
        mg_issue(delay, extra_delay, core);
    }
    if (pos != NULL) {
        mg_player_actpos.x = pos->x + mg_player_pos.x;
        mg_player_actpos.y = pos->y + mg_player_pos.y + mg_player_y_offset;
        mg_player_actpos.z = pos->z + mg_player_pos.z;
    } else {
        mg_player_actpos.x = 0.0f;
        mg_player_actpos.y = 0.0f;
        mg_player_actpos.z = 0.0f;
    }
    /* A core hit starts one turn. */
    if (mg_player_spin != 0) {
        mg_player_spin += mg_player_spin_rate;
        if (mg_player_spin > 0xFFFF) {
            mg_player_spin = 0;
        }
    }
}

static bool mg_fruit(struct mg_wumpa_s *w, struct nuhspecial_s *shape, f32 spd)
{
    if (shape->special == NULL) {
        return false;
    }
    w->pos.y += spd;
    mg_wumpamtx._30 = w->pos.x;
    mg_wumpamtx._31 = w->pos.y;
    mg_wumpamtx._32 = w->pos.z;
    NuSpecialDrawAt(shape, &mg_wumpamtx);
    return MGCheckRng((struct vec2_s *)&w->pos) != 0;
}

static void nw_mg_race_caught(bool core);

static void mg_render(f32 spd, f32 core_spd, bool race)
{
    if (Demo != 0 || mg_wumpa_init == 0) {
        return;
    }
    NuMtxPreRotateY(&mg_wumpamtx, 0x2D8);
    for (int i = 0; i < 32; i++) {
        struct mg_wumpa_s *w = &mg_wumpaobj[i];
        if (w->type == 1) {
            if (mg_fruit(w, &mg_wumpa_shapes[1], spd)) {
                w->type = 0;
                GameSfx(0x2C, &w->pos);
                mg_wumpagibber = mg_scoremaxgibber;
                sw_hack = 1;
                AddScreenWumpa(w->pos.x, w->pos.y, w->pos.z, 1);
                if (race) {
                    nw_mg_race_caught(false);
                }
            }
        } else if (w->type == 2) {
            if (mg_fruit(w, &mg_wumpa_shapes[2], core_spd)) {
                w->type = 0;
                mg_player_spin++;
                if (race) {
                    nw_mg_race_caught(true);
                } else {
                    mg_wumpatot = mg_wumpatot - 3 > -1 ? mg_wumpatot - 3 : 0;
                }
                GameSfx(0x4F, &w->pos);
                mg_scoregibber = mg_scoremaxgibber;
            }
        }
    }
    /* A screen wumpa that lands counts for the minigame (game.c UpdateScreenWumpas). */
    sw_hack = 1;
    UpdateScreenWumpas();
    PANELWUMPAYROT -= 0x666;
    UpdateGameSfx();
}

static void mg_render_score(void)
{
    char buf[16];
    f32 y;

    if (Demo != 0) {
        return;
    }
    if (mg_wumpa_init == 0) {
        mg_scoreoff = 1.0f;
        return;
    }
    if (mg_scoreoff > 0.0f) {
        mg_scoreoff *= 0.9f;
    }
    if (mg_scoreoff > 0.0f) {
        mg_scoreoff -= 1.0f / (f32)nw_hz;
        if (mg_scoreoff < 0.0f) {
            mg_scoreoff = 0.0f;
        }
    }
    if (mg_wumpa_shapes[1].special != NULL) {
        y = BONUSPANELSY - mg_scoreoff * 0.2f;
        sprintf(buf, "%i", mg_wumpatot);
        Text3D(buf, BONUSWUMPATXTSX, y, 1.0f, 0.6f, 0.6f, 0.6f, 2, 1);
        DrawPanel3DObject(-1, BONUSWUMPAOBJSX, y, 1.0f, 0.125f, 0.125f, 0.125f, 0, PANELWUMPAYROT, 0,
                          mg_wumpa_shapes[1].scene, mg_wumpa_shapes[1].special, 1);
    }
    DrawWorldToPanelWumpa();
}

/* NuWorld's frame. */

/* Lets BGLoad's phase 2 go on to the level. */
static void nw_mg_release(void)
{
    if (nw_mg.mode == NW_MG_RACE && nw_mg.caught > nw_minigame_best()) {
        int best = SDL_min(nw_mg.caught, 0xFFFF);
        Game.hub[NW_MG_BEST_HUB].pad1 = (char)(best & 0xFF);
        Game.hub[NW_MG_BEST_HUB].pad2 = (char)(best >> 8);
    }
    nw_mg.state = NW_MG_DONE;
    if (nw_mg.loaded) {
        bgload_complete = 1;
    }
}

static void nw_mg_race_caught(bool core)
{
    if (nw_mg.state != NW_MG_PLAY) {
        return;
    }
    if (core) {
        nw_mg.clock -= NW_MG_CORE_TIME;
        return;
    }
    nw_mg.clock += NW_MG_WUMPA_TIME(nw_mg.stage);
    if (++nw_mg.caught % NW_MG_STAGE_WUMPAS == 0) {
        nw_mg.stage++;
    }
}

static f32 nw_mg_race_speed(f32 base)
{
    f32 s = base;
    for (int i = 0; i < nw_mg.stage && i < 20; i++) {
        s *= 1.08f;
    }
    return s;
}

static void nw_mg_race(struct nupad_s *pad)
{
    if (pad != NULL && (pad->paddata_db & NW_MG_START)) {
        nw_mg_release();
        return;
    }
    if (mg_wumpa_init == 0) {
        return;
    }
    nw_mg.frames++;
    if (nw_mg.state == NW_MG_PLAY) {
        nw_mg.clock -= 1.0f / (f32)nw_hz;
        if (nw_mg.clock <= 0.0f) {
            nw_mg.clock = 0.0f;
            nw_mg.state = NW_MG_LAND;
            nw_mg.frames = 0;
            for (int i = 0; i < 32; i++) {
                mg_wumpaobj[i].type = 0;
            }
        }
    } else if (nw_mg.state == NW_MG_LAND && nw_mg.frames >= NW_MG_LAND_FRAMES(nw_hz)) {
        nw_mg_release();
    }
}

static void nw_mg_original(void)
{
    if (++nw_mg.frames >= nw_mg.hold) {
        nw_mg_release();
    }
}

void MiniGameReset(void)
{
    MiniGameReset__retail();
    memset(&nw_mg, 0, sizeof(nw_mg));
    if (SDL_CompareAndSwapAtomicInt(&nw_mg_asked, 1, 0)) {
        nw_mg.mode = NW_MG_RACE;
        nw_mg.clock = NW_MG_CLOCK;
    } else if (nw_profile.loading_minigame) {
        int ms = 0;
        if (Level == NW_MG_HUB) {
            ms = NW_MG_HUB_LOAD_MS;
        } else if (Level >= 0 && Level < (int)SDL_arraysize(nw_mg_ps2_load_ms)) {
            ms = nw_mg_ps2_load_ms[Level];
        }
        if (ms != 0) {
            nw_mg.mode = NW_MG_ORIGINAL;
            nw_mg.hold = ms * nw_hz / 1000;
        }
    }
    if (nw_mg.mode != NW_MG_NONE) {
        mg_reset();
    }
}

void MiniGame(struct nuvec_s *pos)
{
    MiniGame__retail(pos);
    if (nw_mg.mode == NW_MG_NONE) {
        return;
    }
    if (nw_mg.state != NW_MG_DONE) {
        /* An exchange, so a completion the loader stores meanwhile is not lost. */
        if (!nw_mg.loaded && __atomic_exchange_n(&bgload_complete, 0, __ATOMIC_SEQ_CST)) {
            nw_mg.loaded = true;
        }
    }
    if (nw_mg.mode == NW_MG_ORIGINAL) {
        mg_update(pos, mg_player_rng, true, mg_wumpa_issue_delay, mg_wumpa_issue_extra_delay, 5);
        if (nw_mg.state != NW_MG_DONE) {
            nw_mg_original();
        }
        return;
    }
    int stage = SDL_min(nw_mg.stage, 6);
    mg_update(pos, NW_MG_RACE_RANGE, nw_mg.state == NW_MG_PLAY, SDL_max(mg_wumpa_issue_delay - stage, 4),
              SDL_max(mg_wumpa_issue_extra_delay - stage, 4), 5 + stage / 2);
    if (nw_mg.state != NW_MG_DONE && pos != NULL) {
        nw_mg_race(Pad[0]);
    }
}

void MiniGameRender(void)
{
    MiniGameRender__retail();
    if (nw_mg.mode == NW_MG_ORIGINAL) {
        mg_render(mg_wumpa_spd, mg_wumpacore_spd, false);
    } else if (nw_mg.mode == NW_MG_RACE) {
        mg_render(nw_mg_race_speed(mg_wumpa_spd), nw_mg_race_speed(mg_wumpacore_spd), true);
    }
}

void MiniGameRenderScore(void)
{
    MiniGameRenderScore__retail();
    if (nw_mg.mode == NW_MG_NONE) {
        return;
    }
    mg_render_score();
    if (nw_mg.mode == NW_MG_RACE && nw_mg.state != NW_MG_DONE && mg_wumpa_init != 0 &&
        mg_wumpa_shapes[1].special != NULL) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%.1f", (double)nw_mg.clock);
        Text3D(buf, -BONUSWUMPATXTSX, BONUSPANELSY - mg_scoreoff * 0.2f, 1.0f, 0.6f, 0.6f, 0.6f, 8, 1);
    }
}
