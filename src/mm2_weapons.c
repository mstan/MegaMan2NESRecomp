#include "mm2_net.h"
/* Host L/R actions select acquired weapons through the game's mod adapter. */
#include "mm2_weapons.h"
#include "mm2_coop.h"
#include "mm2_coop_weapons.h"
#include "mm2_bp.h"
#include "mm2_proto.h"
#include "mm2_ws.h"
#include "cyc_input.h"
#include "cyc_host_extras.h"
#include "logical_input.h"
#include "mod_runtime.h"
#include "mod_savestate.h"
#include <stdio.h>
#include <string.h>

bool mm2_world_init(void);
bool mm2_world_ready(void);
uint8_t mm2_world_prg_byte(int bank, unsigned short addr);
static int s_on;
typedef struct {
    char magic[4];
    uint8_t on, previous, pending, pad;
    uint64_t changes;
} WeaponState;
static WeaponState s_players[MM2_COOP_SEATS];
#define W (s_players[mm2_coop_seat()])
int mm2_weapons_enabled(void) { return s_on; }
void mm2_weapons_set(int enabled) {
    if(mm2_net_locked())return;
    s_on = enabled != 0;
    W.pending = W.previous = 0;
    mm2_bp_refresh_hooks();
}
static int acquired(int id) {
    if (!id) return 1;
    return id <= 8 ? (RAM(0x9A) & (1u << (id - 1))) != 0 :
        (RAM(0x9B) & (1u << (id - 9))) != 0;
}
int mm2_weapons_refresh_graphics(void) {
    int next=RAM(Z_weapon);
    if(next>11 || (!mm2_world_ready() && !mm2_world_init()))return 0;
    int high=mm2_world_prg_byte(13,(uint16_t)(0x9664+next));
    for(int i=0;i<256;i++)
        mm2_tp_native_poke((uint16_t)(0x900+i),mm2_world_prg_byte(next<9?5:0,(uint16_t)(high*256+i)));
    for(int i=1;i<4;i++)
        POKE((uint16_t)(A_palette+0x10+i),cyc_mod_peek((uint16_t)(0xD302+next*4+i)));
    return 1;
}
void mm2_weapons_dispatch(void) {
    unsigned fresh = W.pending;
    W.pending = 0;
    if (!s_on || (fresh != CYC_GAME_L && fresh != CYC_GAME_R) ||
        RAM(Z_status) < 3 || RAM(Z_status) > 10 || RAM(Z_scroll_dir) ||
        mm2_coop_stop_blocks() || RAM(Z_out_of_screen) || RAM(Z_boss_ai) == 0xFF ||
        mm2_proto_teleporting() || !RAM(A_obj_hp) || !mm2_world_init()) return;
    int current = RAM(Z_weapon);
    if (current > 11) return;
    int next = current, step = fresh == CYC_GAME_L ? -1 : 1;
    do { next = (next + step + 12) % 12; } while (next != current && !acquired(next));
    if (next == current) return;
    mm2_charge_cancel();
    for (int i = 2; i < 16; i++) POKE((uint16_t)(A_obj_flag + i), 0);
    for (int i = 0; i < 6; i++) POKE((uint16_t)(0x5A0 + i), 0);
    POKE(Z_weapon, (uint8_t)next);
    POKE(0xAB, 0); POKE(0xAC, 0); /* autofire and fractional ammo consumption */
    POKE(Z_hit_type, 0); POKE(Z_timer, 0);
    /* The native menu reads these tables, then uploads eight 32-byte chunks
     * to $0900. Read the same data from the player's ROM, never a bundled copy. */
    mm2_weapons_refresh_graphics();
    int q = RAM(0x66);
    if (q < 16) { POKE((uint16_t)(0x580 + q), 0x2F); POKE(0x66, (uint8_t)(q + 1)); }
    W.changes++;
}
void mm2_weapons_read_input(int blocked) {
    unsigned held = nes_input_game_buttons(mm2_coop_seat()+1) & (CYC_GAME_L | CYC_GAME_R);
    unsigned fresh=held & ~W.previous;
    if(!s_on || blocked || held==(CYC_GAME_L|CYC_GAME_R))W.pending=0;
    else if(mm2_coop_enabled())W.pending|=(uint8_t)fresh;
    else W.pending=(uint8_t)fresh;
    W.previous = (uint8_t)held;
}
void mm2_weapons_clear_pending(int seat) {if(seat>=0 && seat<MM2_COOP_SEATS)s_players[seat].pending=0;}
static void input(void *ctx, uint8_t buttons[2]) {
    (void)ctx;(void)buttons;
    if(!mm2_coop_enabled())mm2_weapons_read_input(0);
}
static void frame_end(void *ctx) {
    (void)ctx;
    if(!mm2_coop_enabled())W.pending=0;
    else if(mm2_scene_get()!=MM2_SCENE_STAGE)for(int seat=0;seat<MM2_COOP_SEATS;seat++)mm2_weapons_clear_pending(seat);
}
static void power_on(void *ctx) { (void)ctx; memset(s_players, 0, sizeof s_players); }
static int get(uint8_t *out, int cap) {
    if (cap < sizeof s_players) return -1;
    for(int i=0;i<MM2_COOP_SEATS;i++) {memcpy(s_players[i].magic,"WC03",4);s_players[i].on=(uint8_t)s_on;}
    memcpy(out, s_players, sizeof s_players); return sizeof s_players;
}
static int valid(const uint8_t *in, int len) {
    if (!len) return !s_on;
    if (!in || len != sizeof s_players) return 0;
    WeaponState next[MM2_COOP_SEATS];memcpy(next,in,sizeof next);
    for(int i=0;i<MM2_COOP_SEATS;i++)if(memcmp(next[i].magic,"WC03",4)||next[i].on!=s_on||next[i].previous>3||next[i].pending>3)return 0;
    return 1;
}
static int set(const uint8_t *in, int len) {
    if (!valid(in, len)) return 0;
    if (len) memcpy(s_players, in, sizeof s_players); else memset(s_players, 0, sizeof s_players);
    return 1;
}
void mm2_weapons_register(void) {
    nes_mod_register_savestate_hook("mm2.weapons", get, set);
    nes_mod_register_savestate_validator("mm2.weapons", valid);
}
int mm2_weapons_json(char *out, int cap) {
    return snprintf(out, (size_t)cap, "\"weapons\":{\"on\":%d,\"id\":%u,\"held\":%u,\"changes\":%llu,\"palette\":[%u,%u,%u]}",
        s_on, RAM(Z_weapon), W.previous, (unsigned long long)W.changes,RAM(A_palette+0x11),RAM(A_palette+0x12),RAM(A_palette+0x13));
}
static bool option(void *ctx, const char *name, const char *value) {
    (void)ctx;
    if (strcmp(name, "--weapon-cycle")) return false;
    mm2_weapons_set(strcmp(value, "off") && strcmp(value, "0")); return true;
}
const CycHostExtras *mm2_weapons_extras(void) {
    static const CycInputProfile profile = {
        .id = "megaman-weapons-1", .game_label = {"Previous weapon (L)", "Next weapon (R)"},
        .game_pad = {"leftshoulder", "rightshoulder"},
        .shortcut_pad = {"none", "leftstick+rightstick", NULL, NULL, NULL, NULL, NULL},
    };
    static const CycHostOption options[] = {{"--weapon-cycle", true, "on|off: L/R cycles acquired weapons"}};
    static const CycHostExtras extras = {.power_on = power_on, .input = input, .frame_end = frame_end,
        .option = option, .options = options, .option_count = 1, .input_profile = &profile};
    return &extras;
}
