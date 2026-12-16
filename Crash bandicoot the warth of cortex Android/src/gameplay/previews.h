#ifndef NUWORLD_GAMEPLAY_PREVIEWS_H
#define NUWORLD_GAMEPLAY_PREVIEWS_H

#include <stdbool.h>

void nw_previews_init(const char *data_root);
void nw_previews_level(void);
void nw_previews_draw(bool on);
void nw_previews_release(void);

#endif
