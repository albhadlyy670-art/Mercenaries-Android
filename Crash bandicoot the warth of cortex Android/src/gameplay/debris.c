#include "nu_types.h"
#include "numath/numathtypes.h"
#include "gamelib/debris.retail.h"
#include "gameplay/hazards.h"
#include "gameplay/hitboxes.h"
#include "gameplay/holiday.h"
#include "gameplay/submarine.h"

s32 DebrisCollisionCheck(struct nuvec_s *pos, f32 radius)
{
    radius = nw_sub_particle(nw_hazards_particle(radius));
    nw_hitboxes_particle(pos, radius);
    return DebrisCollisionCheck__retail(pos, radius);
}

void DebrisDraw(void)
{
    nw_snowfall_draw(nw_holiday_snowfall());
    DebrisDraw__retail();
}
