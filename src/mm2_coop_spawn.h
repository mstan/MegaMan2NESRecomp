#pragma once
#include "mm2_coop.h"

/* Inclusive world coordinates, always inside the active horizontal section.
 * This is simulation input; presentation must not add activation rectangles. */
typedef struct { int left, right; } Mm2SimRect;
int mm2_coop_sim_rects(Mm2SimRect out[MM2_COOP_SEATS]);
/* Every seat: an actor outside generator rules targets all players. */
enum { MM2_SPAWN_ALL = (1u<<MM2_COOP_SEATS)-1 };
int mm2_coop_sim_contains(int x);
int mm2_coop_sim_camera(int x, int fallback);
unsigned mm2_coop_spawn_targets(int slot);
int mm2_coop_spawn_find(void);
void mm2_coop_spawn_reset(void);
void mm2_coop_spawn_register(void);
int mm2_coop_spawn_json(char *out, int cap);
void mm2_coop_spawn_full(unsigned short caller, unsigned char type);
