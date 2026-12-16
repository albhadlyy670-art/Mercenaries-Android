#ifndef NUWORLD_GAMEPLAY_BOSSCUT_H
#define NUWORLD_GAMEPLAY_BOSSCUT_H

#include "nu_types.h"

void nw_boss_cut_finish(u16 flags);
u16 nw_boss_cut_flags(s32 last, s32 next);
void nw_boss_cut_start_before(void);
void nw_boss_cut_start_after(void);

#endif
