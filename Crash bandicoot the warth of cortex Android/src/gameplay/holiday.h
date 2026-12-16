#ifndef NUWORLD_GAMEPLAY_HOLIDAY_H
#define NUWORLD_GAMEPLAY_HOLIDAY_H

#include <stdbool.h>
#include <stddef.h>

#include "gameplay/menutheme.h"
#include "gameplay/props.h"
#include "gameplay/snowfall.h"

typedef enum NwSeason { NW_SEASON_NONE, NW_SEASON_CHRISTMAS, NW_SEASON_COUNT } NwSeason;

#define NW_HOLIDAY_LEVEL_NAME 16

typedef struct NwSeasonData {
    int from, to; /* MMDD, from > to wraps the new year */
    char level[NW_HOLIDAY_LEVEL_NAME];
    NwSnowfall snow;
    NwMenuTheme menu; /* every level */
    NwProps props;
} NwSeasonData;

/* text only, no scene */
bool nw_holiday_parse(NwSeasonData *d, const char *text, size_t size);
const NwSeasonData *nw_holiday_data(NwSeason season);
/* month 1-12 */
NwSeason nw_holiday_pick(int month, int day);

/* auto|off|<id> */
bool nw_holiday_force(const char *arg);
/* -1: auto */
int nw_holiday_forced(void);

/* game thread */
NwSeason nw_holiday_season(void);
/* every level */
NwSeason nw_holiday_menu_season(void);
bool nw_holiday_look(void);
void nw_holiday_level(void);
/* NULL: off */
const NwSnowfall *nw_holiday_snowfall(void);
const NwMenuTheme *nw_holiday_menu_theme(void);
const NwProps *nw_holiday_props(void);

#endif
