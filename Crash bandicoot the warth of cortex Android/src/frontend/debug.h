/* Main thread only. */
#ifndef NUWORLD_FRONTEND_DEBUG_H
#define NUWORLD_FRONTEND_DEBUG_H

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "platform/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

bool nw_debug_init(NwPlatform *p, const char *data_root);
void nw_debug_shutdown(void);

/* True when the window should ignore the event. */
bool nw_debug_event(const SDL_Event *e);
bool nw_debug_wants_keyboard(void);
void nw_debug_show(bool shown);

void nw_debug_frame(void);

/* A menu may be a path, "Debug/Render", for a submenu. */
typedef void (*NwDebugFn)(void *user);

void nw_debug_panel(const char *menu, const char *title, NwDebugFn draw, void *user, bool open);
void nw_debug_panel_key(const char *menu, const char *title, SDL_Scancode key, NwDebugFn draw, void *user);
void nw_debug_toggle(const char *menu, const char *label, bool *value);
/* A grey heading over the menu's next entries. */
void nw_debug_section(const char *menu, const char *label);
/* key (or SDL_SCANCODE_UNKNOWN) also works while the overlay is hidden. */
void nw_debug_action(const char *menu, const char *label, SDL_Scancode key, NwDebugFn run, void *user);

typedef bool (*NwDebugPromptFn)(void *user);

void nw_debug_prompt(const char *title, NwDebugPromptFn draw, void *user);

/* <data root><folder>/<date-time>.<ext>; SDL_free it. */
char *nw_debug_file(const char *folder, const char *ext);

void nw_debug_text(SDL_PRINTF_FORMAT_STRING const char *fmt, ...) SDL_PRINTF_VARARG_FUNC(1);
/* Shown on hovering the item before it. */
void nw_debug_tooltip(const char *text);
void nw_debug_label(const char *text);
bool nw_debug_button(const char *label);
void nw_debug_enable_begin(bool enabled);
void nw_debug_enable_end(void);
bool nw_debug_checkbox(const char *label, bool *value);
void nw_debug_indent(bool in);
/* column: font sizes from the window's left edge. */
void nw_debug_same_line(float column);
bool nw_debug_slider(const char *label, float *value, float lo, float hi, bool log);
bool nw_debug_slider_int(const char *label, int *value, int lo, int hi);
/* nw_debug_slider_int with a % after the value. */
bool nw_debug_slider_percent(const char *label, int *value, int lo, int hi);
bool nw_debug_combo(const char *label, int *index, const char *const *items, int count);
bool nw_debug_filter(const char *hint, char *buf, size_t size);
bool nw_debug_input(const char *label, char *buf, size_t size);
/* Always closed with nw_debug_list_end. */
void nw_debug_list_begin(const char *id, int rows);
void nw_debug_list_sized(const char *id, int rows, float width);
void nw_debug_list_end(void);
void nw_debug_heading(const char *text);
bool nw_debug_selectable(const char *label, bool selected);
bool nw_debug_tree(const char *label, const char *note, bool highlight, bool open);
void nw_debug_tree_end(void);
void nw_debug_warning(const char *text);

#ifdef __cplusplus
}
#endif

#endif
