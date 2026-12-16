#include "nu3d/numtl.h"
#include "nu3d/numtl.retail.h"
#include "gameplay/airindicator.h"
#include "gameplay/bosshealth.h"
#include "gameplay/bosspics.h"
#include "gameplay/firefly.h"
#include "gameplay/hitboxes.h"
#include "gameplay/menutheme.h"
#include "gameplay/previews.h"
#include "gameplay/props.h"
#include "gameplay/snowfall.h"
#include "port/font3d.h"

void NuMtlRelease(void)
{
    NuMtlRelease__retail();
    nw_air_indicator_release();
    nw_boss_health_release();
    nw_boss_pics_release();
    nw_firefly_release();
    nw_hitboxes_release();
    nw_menu_theme_release();
    nw_previews_release();
    nw_props_release();
    nw_snowfall_release();
    nw_font3d_release();
}
