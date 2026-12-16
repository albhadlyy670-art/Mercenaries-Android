#include "gameplay/jetpack.h"

#include <math.h>
#include <stdbool.h>

#include "game/creature.h"
#include "game/gametypes.h"
#include "gameplay/gameplay.h"
#include "nu_port.h"
#include "numath/nuvec.h"
#include "nups2/ps2ctl.h"

/* Declared by no header. */
extern struct MoveInfo GyroMoveInfo;
extern struct crategroup_s CrateGroup[];
extern struct cratecube_s Crate[];
extern s32 CRATEGROUPCOUNT;
extern f32 CRATEHOPSPEED;
extern f32 NuTrigTable[];
extern RailPosition *best_cRPos;
extern u16 best_railangle;
extern struct gtimer_s GameTimer;
extern s32 VEHICLECONTROL;
extern s32 Level;
extern s32 level_part_2;
s32 GetCrateType(struct cratecube_s *crate, s32 flags);
s32 AttackCrate(struct obj_s *obj, struct crategroup_s *group, struct cratecube_s *crate);
void HopCratesAbove(f32 speed, struct crategroup_s *group, struct cratecube_s *crate);

#define NW_JETPACK 0x3B
/* Holds him still for its first three seconds. */
#define NW_JETPACK_ICE_STATION 0x1D
#define NW_JETPACK_X 0x40
#define NW_JETPACK_O 0x20
/* MovePlayer's lock on the controls after turning round. */
#define NW_JETPACK_LOCK NW_HZ(0x19, 0x1E)
/* MovePlayer's heading step: a 16th of the way a frame. */
#define NW_JETPACK_TURN (15.0f / 16.0f)
#define NW_CRATE_TNT 9
#define NW_CRATE_NITRO 0x10
#define NW_CRATE_SLAM_ONLY 0x13

static struct {
    bool saved, step;
    struct nuvec_s mom;
    u32 paddata;
    u8 tap;
    signed char direction;
    u16 hdg;
    int turn_left;
    float turn_k;
} nw_jet;

static bool nw_jetpack_flying(const struct obj_s *obj)
{
    return obj == &Character[0].obj && VEHICLECONTROL == 1 && obj->vehicle == NW_JETPACK;
}

/* MovePlayer's flight on the rail at these shares of its speeds: the speed it steers toward and its step's
   share, 1 with the stick or X/O held, else 0.333. */
static float nw_jetpack_target(const struct obj_s *obj, float side, float climb, float forward, struct nuvec_s *out)
{
    const struct MoveInfo *mi = &GyroMoveInfo;
    struct nuvec_s b = { 0.0f, 0.0f, 0.0f };
    float t = 0.333f;
    if (obj->pad_speed > 0.0f && nw_jet.tap == 0) {
        b.x = obj->pad_dx * mi->WALKSPEED * side;
        b.y = -obj->pad_dz * mi->WALKSPEED * climb;
        NuVecRotateY(&b, &b, best_railangle);
        t = 1.0f;
    }
    u32 held = nw_jet.paddata & (NW_JETPACK_X | NW_JETPACK_O);
    if (nw_jet.tap == 0 && ((held == NW_JETPACK_X && nw_jet.direction == 0) ||
                            (held == NW_JETPACK_O && nw_jet.direction == 1))) {
        float s = (held == NW_JETPACK_X ? 1.0f : -1.0f) * mi->RUNSPEED * forward;
        b.x += NuTrigTable[best_railangle] * s;
        b.z += NuTrigTable[(u16)(best_railangle + 0x4000)] * s;
        t = 1.0f;
    }
    *out = b;
    return t;
}

static float nw_jetpack_ease(float from, float to, float share)
{
    return from + (to - from) * share;
}

void nw_jetpack_before(const struct creature_s *c, const struct nupad_s *pad)
{
    const NwJetpackMovement *m = &nw_profile.movement.jetpack;
    nw_jet.saved = (m->control || m->speed || m->turn) && c == &Character[0] && pad && nw_jetpack_flying(&c->obj);
    nw_jet.step = nw_jet.saved;
    if (!nw_jet.saved) {
        nw_jet.turn_left = 0;
        return;
    }
    nw_jet.mom = c->obj.mom;
    nw_jet.paddata = pad->paddata;
    nw_jet.tap = c->tap;
    nw_jet.direction = c->obj.direction;
    nw_jet.hdg = c->obj.hdg;
}

void nw_jetpack_after(struct creature_s *c)
{
    const NwJetpackMovement *m = &nw_profile.movement.jetpack;
    bool saved = nw_jet.saved;
    nw_jet.saved = nw_jet.step = false;
    if (!saved || !m->turn || c != &Character[0] || !nw_jetpack_flying(&c->obj)) {
        nw_jet.turn_left = 0;
        return;
    }
    /* Turned round this frame: retail set the lock and took a frame off it. */
    if (nw_jet.tap == 0 && c->tap == NW_JETPACK_LOCK - 1 && c->obj.direction != nw_jet.direction) {
        NW_DEVIATION(movement.jetpack.turn);
        int frames = (int)lroundf(m->turn_lock / 100.0f * NW_JETPACK_LOCK);
        frames = frames < 1 ? 1 : frames;
        c->tap = (u8)(frames - 1);
        /* The heading gets as far by the end of the lock as retail's does by the end of its own. */
        nw_jet.turn_left = frames;
        nw_jet.turn_k = 16.0f * (1.0f - powf(NW_JETPACK_TURN, (float)NW_JETPACK_LOCK / frames));
    }
    if (nw_jet.turn_left > 0) {
        NW_DEVIATION(movement.jetpack.turn);
        int step = (s16)(u16)(c->obj.hdg - nw_jet.hdg);
        c->obj.hdg = (u16)(nw_jet.hdg + lroundf(step * nw_jet.turn_k));
        nw_jet.turn_left--;
    }
}

void nw_jetpack_accel(struct nuvec_s *vvel)
{
    const NwJetpackMovement *m = &nw_profile.movement.jetpack;
    struct obj_s *obj = &Character[0].obj;
    if (vvel != &obj->mom) {
        return;
    }
    bool step = nw_jet.step;
    nw_jet.step = false;
    if (!step || !(m->control || m->speed) || !nw_jetpack_flying(obj) || !best_cRPos ||
        obj->dead || (Level == NW_JETPACK_ICE_STATION && GameTimer.frame < (u32)NW_HZ(0x96, 0xB4))) {
        return;
    }
    struct nuvec_s want;
    float t = nw_jetpack_target(obj, 1.0f, 1.0f, 1.0f, &want);
    float share = t * NW_HZ(0.02f, 0.016666668f);
    const struct nuvec_s *from = &nw_jet.mom;
    /* Anything but retail's step on the rail stays as it is. */
    if (fabsf(nw_jetpack_ease(from->x, want.x, share) - vvel->x) > 1e-6f ||
        fabsf(nw_jetpack_ease(from->y, want.y, share) - vvel->y) > 1e-6f ||
        fabsf(nw_jetpack_ease(from->z, want.z, share) - vvel->z) > 1e-6f) {
        return;
    }
    if (m->speed) {
        NW_DEVIATION(movement.jetpack.speed);
        nw_jetpack_target(obj, m->side_speed / 100.0f, m->climb_speed / 100.0f, m->forward_speed / 100.0f, &want);
    }
    if (m->control) {
        NW_DEVIATION(movement.jetpack.control);
        int pct = t == 1.0f ? m->accel : m->stop;
        if (pct != 100) {
            share = 1.0f - powf(1.0f - share, pct / 100.0f);
        }
    }
    vvel->x = nw_jetpack_ease(from->x, want.x, share);
    vvel->y = nw_jetpack_ease(from->y, want.y, share);
    vvel->z = nw_jetpack_ease(from->z, want.z, share);
}

/* Breaks what retail's crate test would meet from below, before retail meets it. */
void nw_jetpack_rotor(struct obj_s *obj)
{
    const NwJetpackMovement *m = &nw_profile.movement.jetpack;
    if (!m->rotor || !nw_jetpack_flying(obj) || obj->dead || level_part_2) {
        return;
    }
    NW_DEVIATION(movement.jetpack.rotor);
    float bot = obj->pos.y + obj->bot * obj->SCALE, top = obj->pos.y + obj->top * obj->SCALE;
    float mid = (bot + top) * 0.5f, reach = top + (top - bot) * (m->rotor_reach / 100.0f), r = obj->RADIUS;
    for (int i = 0; i < CRATEGROUPCOUNT; i++) {
        struct crategroup_s *group = &CrateGroup[i];
        if (obj->pos.x < group->minclip.x - r - 0.5f || obj->pos.x > group->maxclip.x + r + 0.5f ||
            obj->pos.z < group->minclip.z - r - 0.5f || obj->pos.z > group->maxclip.z + r + 0.5f) {
            continue;
        }
        struct nuvec_s v;
        NuVecSub(&v, &obj->pos, &group->origin);
        NuVecRotateY(&v, &v, -group->angle);
        for (int j = 0; j < group->nCrates; j++) {
            struct cratecube_s *crate = &Crate[group->iCrate + j];
            if (!crate->on || crate->appeared || crate->pos.y <= mid || crate->pos.y > reach ||
                v.x < crate->dx * 0.5f - r || v.x > crate->dx * 0.5f + 0.5f + r ||
                v.z < crate->dz * 0.5f - r || v.z > crate->dz * 0.5f + 0.5f + r) {
                continue;
            }
            int type = GetCrateType(crate, 0);
            if (type == -1 || type == 0 || type == NW_CRATE_TNT || type == NW_CRATE_NITRO ||
                type == NW_CRATE_SLAM_ONLY) {
                continue;
            }
            if (AttackCrate(obj, group, crate) == 1) {
                HopCratesAbove(CRATEHOPSPEED, group, crate);
            }
        }
    }
}
