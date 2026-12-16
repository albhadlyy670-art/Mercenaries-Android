#ifndef NUWORLD_GAMEPLAY_MENUTHEME_H
#define NUWORLD_GAMEPLAY_MENUTHEME_H

#include <stdbool.h>
#include <stdint.h>

#define NW_MENU_THEME_COLOURS 4

typedef struct NwMenuTheme {
    int ncolours;
    uint8_t colour[NW_MENU_THEME_COLOURS][3];
} NwMenuTheme;

/* around DrawMenuEntry, DrawMenuEntry2, DrawNameInputTable */
void nw_menu_theme_scope(bool on);
struct numtl_s;
/* NULL: Text3D's own */
struct numtl_s **nw_menu_theme_table(const NwMenuTheme *t, int colour);
void nw_menu_theme_release(void);

#endif
