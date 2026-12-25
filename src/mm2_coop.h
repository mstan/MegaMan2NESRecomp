#pragma once
#include <stdint.h>
/* Seats the co-op adapter can hold. The active count (2 or 3) is a setting;
 * per-seat arrays are sized for the maximum. */
enum { MM2_COOP_SEATS = 3 };
/* Playable characters. Bass currently plays exactly like Mega Man. */
enum { MM2_CHAR_MEGAMAN = 0, MM2_CHAR_PROTOMAN = 1, MM2_CHAR_BASS = 2, MM2_CHARACTERS = 3 };
int mm2_coop_players(void);
int mm2_character_parse(const char *name);
const char *mm2_character_name(int character);
/* Player two's character: the named one, else the partner of player one's
 * (Mega Man beside Proto Man, Proto Man beside anyone else). */
int mm2_coop_second_character(const char *name,int first);
int mm2_coop_enabled(void);
/* Learner Mode: any learner seat active. Player one is never a learner. */
int mm2_coop_learner(void);
int mm2_coop_learners(void);          /* active learner seats, bit per seat */
int mm2_coop_learner_seat(int seat);
int mm2_coop_learner_health(void);
int mm2_coop_show_health(int seat);   /* this seat's health meter is drawn */
/* seats: bit 1 = player two, bit 2 = player three; 0 turns the mode off. */
void mm2_coop_set_learner(unsigned seats, int show_health);
int mm2_coop_seat(void);
int mm2_coop_world_stage(void);
int mm2_coop_scene_active(void);
int mm2_coop_character(int seat);
int mm2_coop_camera_seat(int seat);
int mm2_coop_native_camera(void);
int mm2_coop_view_present(int seat);
int mm2_coop_dispatch(void);
int mm2_coop_contact(void);
void mm2_coop_after_run(void);
int mm2_coop_shared_left(int fallback, int width, int run_left, int run_right);
int mm2_coop_render_x(int seat, int camera, int scroll_direction);
void mm2_coop_enemy_begin(int slot);
void mm2_coop_enemy_end(void);
int mm2_coop_busy(void);
void mm2_coop_draw(void);
void mm2_coop_tick(void);
int mm2_coop_read(int seat, uint16_t addr);
int mm2_coop_menu_ready(int seat);
int mm2_coop_capsule_waiter(void);
int mm2_coop_capsule_missing(void);
int mm2_coop_menu_select(int seat, int weapon);
int mm2_coop_menu_tank(int seat);
void mm2_coop_menu_resume(void);
int mm2_coop_native_chr(uint16_t addr, uint8_t value);
uint32_t mm2_coop_color(int seat, int palette, int index, int flags);
void mm2_coop_hud_capture(void);
void mm2_coop_hud(uint32_t *out, int width, int height, int seat);
int mm2_coop_view(uint32_t *out, int width, int height);
int mm2_coop_shared_fallback(uint32_t *out, int width, int height);
int mm2_coop_view_mode(void);
int mm2_coop_independent(void);
int mm2_coop_simulation_width(void);
int mm2_coop_roster(void);
int mm2_coop_wait_both(void);
int mm2_coop_separate_etanks(void);
/* roster: packed seat characters (base 3: P1 + P2*3 + P3*9) plus
 * (players-2)*27, as mm2_coop_roster returns. */
enum { MM2_COOP_DEFAULT_ROSTER = MM2_CHAR_MEGAMAN + MM2_CHAR_PROTOMAN*3 + MM2_CHAR_BASS*9 };
int mm2_coop_pack_roster(int players,int p1,int p2,int p3);
void mm2_coop_configure(int enabled,int independent,int roster,int view,int wait_both,int separate_etanks);
/* players: 2 or 3; chars: one MM2_CHAR_* per seat. */
void mm2_coop_configure_roster(int players,const uint8_t chars[MM2_COOP_SEATS]);
void mm2_coop_view_register(void);
void mm2_coop_view_reset(void);
int mm2_coop_json(char *out, int cap);
int mm2_coop_view_json(char *out, int cap);
void mm2_coop_register(void);
const struct CycHostExtras *mm2_coop_extras(void);
