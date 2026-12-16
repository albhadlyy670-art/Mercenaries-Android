#ifndef NUWORLD_GAMEPLAY_PLANE_H
#define NUWORLD_GAMEPLAY_PLANE_H

#include <stdbool.h>
#include <stdint.h>

struct GLIDERSTRUCT;
struct nupad_s;
struct nuvec_s;

/* ControlGlider: true when it ran retail with the plane's stick and easing. */
bool nw_plane_control(struct GLIDERSTRUCT *glider, struct nupad_s *pad);
/* GliderFire: true when it ran retail and aimed the new shot. */
bool nw_plane_fire(struct GLIDERSTRUCT *glider, struct nupad_s *pad);
bool nw_plane_move(struct GLIDERSTRUCT *glider, float dt);
bool nw_plane_move_boss(struct GLIDERSTRUCT *glider);
bool nw_plane_collide(struct nuvec_s *pos, float radius, int32_t enemy, float yscale, int32_t debris, int32_t reflect,
                      int32_t *hit);
bool nw_plane_hit_things(struct GLIDERSTRUCT *glider);

#endif
