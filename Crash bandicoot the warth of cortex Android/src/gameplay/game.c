#include "nu_types.h"

#include "game/gametypes.h"
#include "game/creature.h"
#include "game/game.retail.h"
#include "gameplay/bosscut.h"
#include "gameplay/bosspics.h"
#include "gameplay/fixes.h"
#include "gameplay/gems.h"
#include "gameplay/holiday.h"
#include "gameplay/hubgem.h"
#include "gameplay/jeep.h"
#include "gameplay/menutheme.h"
#include "gameplay/previews.h"
#include "gameplay/submarine.h"
#include "gameplay/timetrial.h"
#include "nups2/ps2ctl.h"
#include "port/nameentry.h"
#include "port/savemenu.h"
#include "port/autosave.h"
#include "port/menu.h"

/* Declared by no header. */
extern s32 new_level;
extern u16 new_lev_flags;

void NewGame(void)
{
    nw_autosave_leave();
    NewGame__retail();
}

void CheckFinish(struct obj_s *obj)
{
    int before = new_level;
    u16 flags = new_lev_flags;
    float top = nw_fix_finish_top(obj);
    CheckFinish__retail(obj);
    obj->top = top;
    nw_boss_cut_finish(flags);
    if (obj->finished == 1 && new_level != -1 && new_level != before) {
        nw_autosave_checkpoint(true);
    }
}

void InitObjectTable(void)
{
    InitObjectTable__retail();
    nw_gems_objects();
    nw_hubgem_level();
    nw_holiday_level();
    nw_boss_pics_level();
    nw_previews_level();
}

void HubDrawItems(void)
{
    nw_previews_draw(true);
    HubDrawItems__retail();
    nw_previews_draw(false);
}

void DrawMenuEntry(struct cursor_s *cursor, char *txt, f32 *x, f32 *y, s32 *i)
{
    nw_menu_theme_scope(true);
    DrawMenuEntry__retail(cursor, txt, x, y, i);
    nw_menu_theme_scope(false);
}

void DrawMenuEntry2(struct cursor_s *cursor, char *txt0, char *txt1, f32 *x, f32 *y, s32 *i)
{
    nw_menu_theme_scope(true);
    DrawMenuEntry2__retail(cursor, txt0, txt1, x, y, i);
    nw_menu_theme_scope(false);
}

void DrawNameInputTable(struct cursor_s *cursor, f32 x0, f32 y0)
{
    nw_menu_theme_scope(true);
    DrawNameInputTable__retail(cursor, x0, y0);
    nw_menu_theme_scope(false);
}

void DrawTransporters(void)
{
    DrawTransporters__retail();
    nw_hubgem_draw();
}

u16 SeekRot(u16 a, u16 b, s32 shift)
{
    u16 hdg;
    return nw_jeep_steer(a, b, shift, &hdg) ? hdg : SeekRot__retail(a, b, shift);
}

s32 HitWumpa(struct obj_s *obj, s32 destroy)
{
    return nw_sub_fruit() ? 0 : HitWumpa__retail(obj, destroy);
}

void StartTimeTrial(struct nuvec_s *pos, s32 clock)
{
    StartTimeTrial__retail(pos, clock);
    nw_time_trial_started();
}

void UpdateWumpa(void)
{
    nw_time_trial_fruit(true);
    UpdateWumpa__retail();
    nw_time_trial_fruit(false);
}

/* Native name entry and save menus use retail's navigation and input guards. */
void ProcMenu(struct cursor_s *cursor, struct nupad_s *pad)
{
    int x = cursor->x;
    int menu = cursor->menu;

    uint32_t taken = 0, typed = nw_nameentry_proc(cursor, pad, &taken);
    nw_menu_buttons(pad && cursor->button_lock <= 1 ? pad->paddata_db : 0); /* retail reads none while locked */
    ProcMenu__retail(cursor, pad);
    nw_nameentry_done(pad, typed, taken);
    nw_savemenu_proc(cursor, pad, x);
    if (menu == 15 && cursor->menu != 15) {
        nw_nameentry_finish();
        nw_autosave_checkpoint(true);
    }
    if (menu == 22 && cursor->menu == -1) {
        nw_menu_autosave_loaded(cursor);
    }
    if (menu == 8 && new_level != -1) {
        nw_autosave_checkpoint(false);
    }
}
