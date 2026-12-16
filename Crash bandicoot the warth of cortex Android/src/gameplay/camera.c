#include "game/creature.h"
#include "game/gametypes.h"
#include "game/camera.retail.h"
#include "gameplay/fixes.h"
#include "gameplay/hubgem.h"
#include "gameplay/steadycam.h"

void InitRails(void)
{
    InitRails__retail();
    nw_fix_gauntlet_rail();
}

void MoveGameCamera(struct cammtx_s *GameCamera, struct obj_s *obj)
{
    if (nw_hubgem_camera(GameCamera)) {
        return;
    }
    nw_steadycam_before(GameCamera, obj);
    MoveGameCamera__retail(GameCamera, obj);
    nw_steadycam_after(obj);
}
