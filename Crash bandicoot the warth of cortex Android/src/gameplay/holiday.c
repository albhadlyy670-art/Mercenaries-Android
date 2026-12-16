#include "gameplay/holiday.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "nu_types.h"
#include "game/main.retail.h"
#include "gameplay/gameplay.h"
#include "gameplay/roomlook.h"
#include "platform/log.h"
#include "port/level.h"
#include "save/savedoc.h"

extern const unsigned char nw_holiday_christmas_toml[], nw_holiday_christmas_look_toml[], nw_holiday_christmas_nws[];
extern const size_t nw_holiday_christmas_toml_size, nw_holiday_christmas_look_toml_size,
    nw_holiday_christmas_nws_size;

extern s32 Level;

static const struct {
    const char *id;
    const unsigned char *toml, *look, *scene;
    const size_t *toml_size, *look_size, *scene_size;
} nw_seasons[NW_SEASON_COUNT] = {
    [NW_SEASON_CHRISTMAS] = { "christmas", nw_holiday_christmas_toml, nw_holiday_christmas_look_toml,
                              nw_holiday_christmas_nws, &nw_holiday_christmas_toml_size,
                              &nw_holiday_christmas_look_toml_size, &nw_holiday_christmas_nws_size },
};

static int nw_holiday_forced_season = -1;
/* game thread, set at level load */
static NwSeason nw_holiday_now;
static int nw_holiday_level_now = -1;

static const NwDocValue *nw_holiday_value(const NwDoc *doc, const char *table, const char *name, NwDocType type)
{
    const char *path[1] = { table };
    const NwDocTable *t = table ? nw_doc_table(doc, path, 1) : doc->tables[0];
    const NwDocValue *v = t ? nw_doc_get(t, name) : NULL;
    if (!v || v->type != type) {
        SDL_SetError("%s%s%s", table ? table : "", table ? "." : "", name);
        return NULL;
    }
    return v;
}

static bool nw_holiday_int(const NwDoc *doc, const char *table, const char *name, int64_t lo, int64_t hi, int *out)
{
    const NwDocValue *v = nw_holiday_value(doc, table, name, NW_DOC_INT);
    if (!v || v->i < lo || v->i > hi) {
        return SDL_SetError("%s.%s", table, name);
    }
    *out = (int)v->i;
    return true;
}

static bool nw_holiday_milli(const NwDoc *doc, const char *table, const char *name, int64_t lo, int64_t hi,
                             float *out)
{
    int i;
    if (!nw_holiday_int(doc, table, name, lo, hi, &i)) {
        return false;
    }
    *out = (float)i / 1000.0f;
    return true;
}

static bool nw_holiday_colours(const NwDoc *doc, const char *table, const char *name, NwMenuTheme *t)
{
    const NwDocValue *v = nw_holiday_value(doc, table, name, NW_DOC_ARRAY);
    if (!v || v->len > NW_MENU_THEME_COLOURS) {
        return SDL_SetError("%s.%s: up to %d colours", table, name, NW_MENU_THEME_COLOURS);
    }
    for (size_t i = 0; i < v->len; i++) {
        if (v->items[i].type != NW_DOC_INT || v->items[i].i < 0 || v->items[i].i > 0xFFFFFF) {
            return SDL_SetError("%s.%s: colours are 0xRRGGBB", table, name);
        }
        for (int k = 0; k < 3; k++) {
            t->colour[i][k] = (uint8_t)(v->items[i].i >> (16 - 8 * k));
        }
    }
    t->ncolours = (int)v->len;
    return true;
}

static bool nw_holiday_name(const NwDocValue *v, char *out, size_t cap)
{
    if (!v || v->type != NW_DOC_STR || !v->len || v->len >= cap ||
        SDL_strnlen((const char *)v->bytes, v->len) != v->len) {
        return false;
    }
    SDL_memcpy(out, v->bytes, v->len);
    out[v->len] = 0;
    return true;
}

static bool nw_holiday_level_name(const NwDoc *doc, NwSeasonData *d)
{
    return nw_holiday_name(nw_holiday_value(doc, NULL, "level", NW_DOC_STR), d->level, sizeof(d->level)) ||
           SDL_SetError("level: a level's file name, up to %d bytes", NW_HOLIDAY_LEVEL_NAME - 1);
}

static bool nw_holiday_blink(const NwDoc *doc, NwProps *p)
{
    const NwDocValue *v = nw_holiday_value(doc, "props", "blink", NW_DOC_ARRAY);
    if (!v || v->len > NW_PROPS_BLINK) {
        return SDL_SetError("props.blink: up to %d material names", NW_PROPS_BLINK);
    }
    for (size_t i = 0; i < v->len; i++) {
        if (!nw_holiday_name(&v->items[i], p->blink[i], sizeof(p->blink[i]))) {
            return SDL_SetError("props.blink: material names of up to %d bytes", NW_SCENE_MATERIAL_NAME);
        }
    }
    p->nblink = (int)v->len;
    return true;
}

/* "MM-DD" */
static bool nw_holiday_date(const NwDoc *doc, const char *name, int *out)
{
    const NwDocValue *v = nw_holiday_value(doc, NULL, name, NW_DOC_STR);
    const char *s = v ? (const char *)v->bytes : NULL;
    if (!v || v->len != 5 || s[2] != '-' || !SDL_isdigit(s[0]) || !SDL_isdigit(s[1]) || !SDL_isdigit(s[3]) ||
        !SDL_isdigit(s[4])) {
        return SDL_SetError("%s: not MM-DD", name);
    }
    int month = (s[0] - '0') * 10 + (s[1] - '0'), day = (s[3] - '0') * 10 + (s[4] - '0');
    if (month < 1 || month > 12 || day < 1 || day > 31) {
        return SDL_SetError("%s: no day %.5s", name, s);
    }
    *out = month * 100 + day;
    return true;
}

bool nw_holiday_parse(NwSeasonData *d, const char *text, size_t size)
{
    NwDoc doc;
    memset(d, 0, sizeof(*d));
    if (!nw_doc_init(&doc)) {
        return false;
    }
    int colour = 0;
    bool ok = nw_doc_parse(&doc, text, size) && nw_holiday_date(&doc, "from", &d->from) &&
              nw_holiday_date(&doc, "to", &d->to) && nw_holiday_level_name(&doc, d) &&
              nw_holiday_int(&doc, "snow", "layers", 0, NW_SNOWFALL_LAYERS, &d->snow.layers) &&
              nw_holiday_int(&doc, "snow", "flakes", 1, NW_SNOWFALL_FLAKES, &d->snow.flakes) &&
              nw_holiday_milli(&doc, "snow", "range_milli", 1000, 100000, &d->snow.range) &&
              nw_holiday_milli(&doc, "snow", "size_milli", 1000, 10000000, &d->snow.size) &&
              nw_holiday_milli(&doc, "snow", "density_milli", 0, 255000, &d->snow.density) &&
              nw_holiday_milli(&doc, "snow", "fall_milli", -1000, 1000, &d->snow.fall) &&
              nw_holiday_milli(&doc, "snow", "sway_milli", 0, 1000, &d->snow.sway) &&
              nw_holiday_int(&doc, "snow", "colour", 0, 0xFFFFFF, &colour) &&
              nw_holiday_colours(&doc, "menu", "select", &d->menu) && nw_holiday_blink(&doc, &d->props) &&
              nw_holiday_int(&doc, "props", "blink_ms", 100, 10000, &d->props.blink_ms) &&
              nw_holiday_int(&doc, "props", "lit", 0, d->props.nblink, &d->props.lit) &&
              nw_holiday_int(&doc, "props", "dim_percent", 0, 100, &d->props.dim);
    for (int k = 0; k < 3; k++) {
        d->snow.colour[k] = (float)((colour >> (16 - 8 * k)) & 0xFF) / 255.0f;
    }
    nw_doc_free(&doc);
    return ok;
}

const NwSeasonData *nw_holiday_data(NwSeason season)
{
    static NwSeasonData data[NW_SEASON_COUNT];
    static int state[NW_SEASON_COUNT];
    if (season <= NW_SEASON_NONE || season >= NW_SEASON_COUNT) {
        return NULL;
    }
    if (!state[season]) {
        state[season] = nw_holiday_parse(&data[season], (const char *)nw_seasons[season].toml,
                                         *nw_seasons[season].toml_size)
                            ? 1
                            : -1;
        if (state[season] < 0) {
            nw_log_warn(NW_LOG_GAME, "holiday %s: %s", nw_seasons[season].id, SDL_GetError());
        }
        data[season].props.scene = nw_seasons[season].scene;
        data[season].props.size = *nw_seasons[season].scene_size;
    }
    return state[season] > 0 ? &data[season] : NULL;
}

NwSeason nw_holiday_pick(int month, int day)
{
    int d = month * 100 + day;
    for (int s = NW_SEASON_NONE + 1; s < NW_SEASON_COUNT; s++) {
        const NwSeasonData *data = nw_holiday_data((NwSeason)s);
        if (data && (data->from <= data->to ? d >= data->from && d <= data->to : d >= data->from || d <= data->to)) {
            return (NwSeason)s;
        }
    }
    return NW_SEASON_NONE;
}

bool nw_holiday_force(const char *arg)
{
    if (SDL_strcmp(arg, "auto") == 0 || SDL_strcmp(arg, "off") == 0) {
        nw_holiday_forced_season = arg[0] == 'a' ? -1 : NW_SEASON_NONE;
        return true;
    }
    for (int s = NW_SEASON_NONE + 1; s < NW_SEASON_COUNT; s++) {
        if (SDL_strcmp(arg, nw_seasons[s].id) == 0) {
            nw_holiday_forced_season = s;
            return true;
        }
    }
    return false;
}

int nw_holiday_forced(void)
{
    return nw_holiday_forced_season;
}

static void nw_holiday_decide(void)
{
    SDL_Time now;
    SDL_DateTime date;
    if (nw_holiday_forced_season >= 0) {
        nw_holiday_now = (NwSeason)nw_holiday_forced_season;
    } else if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &date, true)) {
        nw_holiday_now = nw_holiday_pick(date.month, date.day);
    } else {
        nw_holiday_now = NW_SEASON_NONE;
    }
    const NwSeasonData *d = nw_holiday_data(nw_holiday_now);
    nw_holiday_level_now = d ? nw_level_index(d->level) : -1;
}

NwSeason nw_holiday_season(void)
{
    return nw_profile.holiday && nw_holiday_level_now >= 0 && Level == nw_holiday_level_now ? nw_holiday_now
                                                                                             : NW_SEASON_NONE;
}

NwSeason nw_holiday_menu_season(void)
{
    return nw_profile.holiday ? nw_holiday_now : NW_SEASON_NONE;
}

bool nw_holiday_look(void)
{
    nw_holiday_decide();
    NwSeason s = nw_holiday_season();
    if (s == NW_SEASON_NONE) {
        return false;
    }
    NW_DEVIATION(holiday);
    NwRoomLook look;
    nw_room_look_default(&look);
    if (!nw_room_look_parse(&look, (const char *)nw_seasons[s].look, *nw_seasons[s].look_size)) {
        nw_log_warn(NW_LOG_GAME, "holiday %s look: %s", nw_seasons[s].id, SDL_GetError());
        return false;
    }
    nw_room_look_set(&look);
    return true;
}

void nw_holiday_level(void)
{
    nw_holiday_decide();
}

const NwSnowfall *nw_holiday_snowfall(void)
{
    const NwSeasonData *d = nw_holiday_data(nw_holiday_season());
    if (!d) {
        return NULL;
    }
    NW_DEVIATION(holiday);
    return &d->snow;
}

const NwMenuTheme *nw_holiday_menu_theme(void)
{
    const NwSeasonData *d = nw_holiday_data(nw_holiday_menu_season());
    if (!d) {
        return NULL;
    }
    NW_DEVIATION(holiday);
    return &d->menu;
}

const NwProps *nw_holiday_props(void)
{
    const NwSeasonData *d = nw_holiday_data(nw_holiday_season());
    if (!d) {
        return NULL;
    }
    NW_DEVIATION(holiday);
    return &d->props;
}

void DrawWorld(void)
{
    DrawWorld__retail();
    nw_props_draw(nw_holiday_props());
}
