#ifndef NUWORLD_GAMEPLAY_JETPACK_H
#define NUWORLD_GAMEPLAY_JETPACK_H

struct creature_s;
struct nupad_s;
struct nuvec_s;
struct obj_s;

/* MovePlayer around retail. */
void nw_jetpack_before(const struct creature_s *c, const struct nupad_s *pad);
void nw_jetpack_after(struct creature_s *c);
/* NewTerrainScaleY, before retail: MovePlayer has stepped the jetpack's speed. */
void nw_jetpack_accel(struct nuvec_s *vvel);
/* CrateCollisions, before retail. */
void nw_jetpack_rotor(struct obj_s *obj);

#endif
