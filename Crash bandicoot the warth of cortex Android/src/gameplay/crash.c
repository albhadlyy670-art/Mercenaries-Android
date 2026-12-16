#include "gameplay/crash.h"

#include "game/creature.h"

/* Declared by no header. */
extern s32 VEHICLECONTROL;

static bool nw_on_foot(const struct creature_s *c, int character)
{
    return c->obj.character == character && VEHICLECONTROL != 2 && !(VEHICLECONTROL == 1 && c->obj.vehicle != -1);
}

bool nw_crash_on_foot(const struct creature_s *c)
{
    return nw_on_foot(c, 0);
}

bool nw_coco_on_foot(const struct creature_s *c)
{
    return nw_on_foot(c, 1);
}

static const NwCrashMovement nw_none;

const NwCrashMovement *nw_character(const struct creature_s *c)
{
    static NwCrashMovement coco;
    if (c->obj.character == 0) {
        return &nw_profile.movement.crash;
    }
    if (c->obj.character != 1) {
        return &nw_none;
    }
#define NW_FOOT_COPY(f, ...) coco.f = nw_profile.movement.coco.f;
    NW_COCO_SHARED(NW_FOOT_COPY, NW_FOOT_COPY, NW_FOOT_COPY)
#undef NW_FOOT_COPY
    return &coco;
}

const NwCrashMovement *nw_foot(const struct creature_s *c)
{
    return nw_crash_on_foot(c) || nw_coco_on_foot(c) ? nw_character(c) : &nw_none;
}
