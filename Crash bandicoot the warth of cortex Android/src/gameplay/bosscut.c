#include "gameplay/bosscut.h"

#include "gameplay/gameplay.h"

extern s32 Level, new_level, GameMode, gamecut_hack;
extern u16 new_lev_flags;

#define NW_BOSS_BEATEN 0x800
#define NW_BOSS_CUT_HUB 0x25

static s32 nw_boss_cut_level = -1;
static bool nw_boss_cut_arrival;

void nw_boss_cut_finish(u16 flags)
{
    if (nw_profile.first_boss_cut && (flags & NW_BOSS_BEATEN) && !(new_lev_flags & NW_BOSS_BEATEN) &&
        new_level == NW_BOSS_CUT_HUB) {
        nw_boss_cut_level = Level;
    }
}

u16 nw_boss_cut_flags(s32 last, s32 next)
{
    s32 level = nw_boss_cut_level;
    nw_boss_cut_level = -1;
    if (!nw_profile.first_boss_cut || level < 0 || last != level || next != NW_BOSS_CUT_HUB) {
        return 0;
    }
    NW_DEVIATION(first_boss_cut);
    return NW_BOSS_BEATEN;
}

void nw_boss_cut_start_before(void)
{
    nw_boss_cut_arrival = nw_profile.first_boss_cut && Level == NW_BOSS_CUT_HUB && GameMode == 1 && gamecut_hack == 1;
    if (nw_boss_cut_arrival) {
        NW_DEVIATION(first_boss_cut);
        GameMode = 0;
    }
}

void nw_boss_cut_start_after(void)
{
    if (nw_boss_cut_arrival) {
        GameMode = 1;
        nw_boss_cut_arrival = false;
    }
}
