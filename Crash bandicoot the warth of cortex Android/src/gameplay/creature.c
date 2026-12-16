#include <string.h>

#include "game/creature.h"
#include "game/creature.retail.h"
#include "gameplay/airindicator.h"
#include "gameplay/bosscut.h"
#include "gameplay/fixes.h"
#include "gameplay/gems.h"
#include "gameplay/ground.h"
#include "gameplay/hubcrunch.h"
#include "gameplay/hubgem.h"
#include "gameplay/hitboxes.h"
#include "gameplay/jetpack.h"
#include "gameplay/mech.h"
#include "gameplay/slidespin.h"
#include "gameplay/submarine.h"
#include "nups2/ps2ctl.h"

void MovePlayer(struct creature_s *c, struct nupad_s *pad)
{
    static struct nupad_s aim;
    nw_mech_aim(c);
    nw_sub_move(c);
    pad = nw_crunch_pad(c, pad);
    pad = nw_mech_pad(c, pad, &aim);
    nw_jetpack_before(c, pad);
    MovePlayer__retail(c, pad);
    nw_jetpack_after(c);
    nw_crunch_push(c);
}

void PlayerStartPos(struct creature_s *c, struct nuvec_s *pos)
{
    nw_boss_cut_start_before();
    PlayerStartPos__retail(c, pos);
    nw_boss_cut_start_after();
}

void CloseCreatures(void)
{
    nw_crunch_close();
    nw_hubgem_close();
    CloseCreatures__retail();
    /* Ending movies can update 3D font objects after the level's models are freed. */
    memset(CRemap, -1, sizeof(CRemap));
}

void LoadCharacterModels(void)
{
    nw_fix_slice_models_before();
    LoadCharacterModels__retail();
    nw_fix_slice_models_after();
    nw_ground_loaded();
    nw_gems_models();
}

void DrawCreatures(struct creature_s *c, s32 count, s32 render, s32 shadow)
{
    nw_slide_spin_lean(c, count);
    DrawCreatures__retail(c, count, render, shadow);
    nw_slide_spin_unlean();
    if (c == &Character[0] && count == 1 && render && shadow) {
        nw_air_indicator_draw(c);
        nw_crunch_draw();
        nw_hitboxes_draw();
    }
}
