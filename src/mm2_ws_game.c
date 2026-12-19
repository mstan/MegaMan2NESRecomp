/* mm2_ws_game.c - the game's own logic under the widescreen mod.
 *
 * Spawning: home/find_objects.asm keeps two table cursors per kind (enemies,
 * items) and brings an entry to life when its (screen, X) enters the window
 * [camera, camera + 255], the camera's screen and X in $20/$1F.  The window is
 * computed into $08-$0B and compared there; the hook at that point widens it
 * to the part of the stage the wide view shows, limited to the current
 * horizontal run (the screens a section scrolls through: $14-$15), so a
 * shaft or a boss room never spawns what lies beside it in the map. */
#include "mm2_ws.h"
#include "mm2_coop.h"
#include "mm2_coop_spawn.h"
#include "mm2_coop_overflow.h"
#include "mm2_net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_function_hooks.h"
#include "mod_savestate.h"

int g_mm2_view_width = 256;

static int s_enabled;
enum { ST_SPAWN_WIDE, ST_SPAWN_CLASSIC, ST_FRAMES_ENEMY, ST_FRAMES_WEAPON, ST_KILL_NATIVE, ST_KILL_MARGIN, ST_HIT_NATIVE, ST_HIT_MARGIN, ST_WEAPON_MARGIN, ST_DORMANT, ST_ACTIVATED, ST_EVICTED, ST_SLOT_FULL, ST_RESERVE, ST_STAND_FRAMES, ST_DAMAGE_NEAR, ST_DAMAGE_FAR, ST_ZONE_PROTECT, ST_COUNT };
static uint64_t s_stat[ST_COUNT];
static uint8_t s_was_killed[32], s_prev_hp[32];

uint64_t mm2_game_stat(int which) { return which >= 0 && which < ST_COUNT ? s_stat[which] : 0; }

static int s_slots_hist[17];
static int s_prev_mm_hp;
static inline int obj16(int slot);
static uint8_t s_dstate[32];
static uint16_t s_dtag[32];
enum { D_NONE = 0, D_DORMANT, D_ACTIVE, D_SKIP };

void mm2_game_reset(void) { memset(s_stat, 0, sizeof s_stat); memset(s_slots_hist, 0, sizeof s_slots_hist); memset(s_dstate, 0, sizeof s_dstate); mm2_coop_spawn_reset(); }
/* Evidence for the probes: enemies the player's weapons killed (the handler's
 * kill sets the type to $06, 'killed'), by whether they stood in the native
 * picture or beyond it. */
void mm2_game_frame_end(void) {
    int cam = camera16(), used = 0;
    for (int k = 0x10; k < 0x20; k++) {
        if (!(RAM(RAM_aobject_flag + k) & 0x80)) s_dstate[k] = D_NONE; else used++;
        int killed = (RAM(RAM_aobject_flag + k) & 0x80) && RAM(RAM_aobject_pointer + k) == 0x06;
        if (killed && !s_was_killed[k]) {
            int rel = (RAM(RAM_aobject_screen + k) << 8 | RAM(RAM_aobject_xcoord + k)) - cam;
            s_stat[rel < 0 || rel >= 256 ? ST_KILL_MARGIN : ST_KILL_NATIVE]++;
        }
        s_was_killed[k] = (uint8_t)killed;
        int hp = RAM(0x06C0 + k);
        if ((RAM(RAM_aobject_flag + k) & 0x80) && s_prev_hp[k] && hp < s_prev_hp[k] && hp != 0x14) {
            int rel = (RAM(RAM_aobject_screen + k) << 8 | RAM(RAM_aobject_xcoord + k)) - cam;
            s_stat[rel < 0 || rel >= 256 ? ST_HIT_MARGIN : ST_HIT_NATIVE]++;
        }
        s_prev_hp[k] = (uint8_t)((RAM(RAM_aobject_flag + k) & 0x80) ? hp : 0);
    }
    for (int k = 2; k <= 9; k++) {
        if (!(RAM(RAM_aobject_flag + k) & 0x80)) continue;
        int rel = (RAM(RAM_aobject_screen + k) << 8 | RAM(RAM_aobject_xcoord + k)) - cam;
        if (rel < 0 || rel >= 256) s_stat[ST_WEAPON_MARGIN]++;
    }
    s_slots_hist[used]++;
    /* Mega Man's damage with an object near (a hit) or none within 80 pixels (a phantom hit would
     * look like this; spikes and pits do too, which the original has as well) */
    int hp = RAM(0x06C0);
    if (s_prev_mm_hp && hp < s_prev_mm_hp && hp > 0) {
        int near = 0, mm = obj16(0);
        for (int k = 0x10; k < 0x20; k++) {
            if (!(RAM(RAM_aobject_flag + k) & 0x80)) continue;
            int d = obj16(k) - mm;
            if (d < 0) d = -d;
            if (d <= 80) near = 1;
        }
        s_stat[near ? ST_DAMAGE_NEAR : ST_DAMAGE_FAR]++;
    }
    s_prev_mm_hp = hp;
}

/* The wide view's world span for the camera now: left inclusive, right inclusive. */
void mm2_game_view(int *left, int *right) {
    int cam = camera16();
    int w = g_mm2_view_width;
    int run_left = mm2_run_left(RAM(RAM_zstart_scrolling_mapset));
    int run_right = mm2_run_right(RAM(RAM_zend_scrolling_mapset));
    if(mm2_coop_enabled() && !mm2_coop_independent()) {
        int vl=mm2_coop_shared_left(cam,w,run_left,run_right);
        *left=vl<run_left?run_left:vl;*right=vl+w-1;
        if(*right>=run_right)*right=run_right-1;
        return;
    }
    if (w <= 256 || cam < run_left || cam + 256 > run_right) {
        *left = cam;
        *right = cam + 255;
        return;
    }
    int nx0;
    int vl = mm2_view_left(cam, w, run_left, run_right, &nx0);
    int l = vl < run_left ? run_left : vl;
    int r = vl + w - 1;
    if (r > run_right - 1) r = run_right - 1;
    if (l > cam) l = cam;
    if (r < cam + 255) r = cam + 255;
    *left = l;
    *right = r;
}

/* Free enemy/item slots ($10-$1F). */
static int free_enemy_slots(void) {
    int n = 0;
    for (int k = 0x10; k < 0x20; k++) n += !(RAM(RAM_aobject_flag + k) & 0x80);
    return n;
}
enum { SLOT_RESERVE = 4, MAX_SLOTS_SEEN = 16 };

/* The spawn tables of the stage's bank: enemies ($B600 screens, $B700 X, 256 entries), items
 * ($BA00, $BA40, 64), each ended by screen $FF; an entry's place is screen * 256 + X. */
static int entry_pos(int stage, int kind, int idx) {
    if (idx < 0 || idx >= (kind ? 64 : 256)) return -1;
    int sc = mm2_world_bank_byte(stage, (uint16_t)((kind ? 0xBA00 : 0xB600) + idx));
    int x = mm2_world_bank_byte(stage, (uint16_t)((kind ? 0xBA40 : 0xB700) + idx));
    return sc == 0xFF ? -1 : sc * 256 + x;
}

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* The wide window must not consume more spawn entries than there are free slots: the original
 * window's own entries come first (they are consumed even when no slot is free, which is the
 * original's loss), then the extra ones nearest the camera, leaving SLOT_RESERVE slots; an extra
 * entry that does not fit stays in the table for when the camera reaches it. */
static int s_dbg[8];
static void limit_window(int *l, int *r, int cam, int stage, int right) {
    int free = free_enemy_slots(), cap = 32, n0 = 0, n_extra = 0;
    int extra[64 + 256];
    (void)cap;
    for (int kind = 0; kind < 2; kind++) {
        if (right) {
            int idx = RAM(kind ? RAM_zright_items_index : RAM_zright_enemies_index), p;
            while ((p = entry_pos(stage, kind, idx)) >= 0 && p <= cam + 255) {
                if (kind || !mm2_game_skip_enemy(stage, idx)) n0++;
                idx++;
            }
            while ((p = entry_pos(stage, kind, idx)) >= 0 && p <= *r && n_extra < 300) {
                /* The Wily 1 controller locks the camera immediately. Leave
                 * it in the table until the camera reaches the final page. */
                if (!kind && stage == 8 && mm2_world_bank_byte(stage, 0xB900 + idx) == 0x64) {
                    *r = p - 1;
                    break;
                }
                if (kind || !mm2_game_skip_enemy(stage, idx)) extra[n_extra++] = p;
                idx++;
            }
        } else {
            int idx = RAM(kind ? RAM_zleft_items_index : RAM_zleft_enemies_index) - 1, p;
            while ((p = entry_pos(stage, kind, idx)) >= 0 && p >= cam) {
                if (kind || !mm2_game_skip_enemy(stage, idx)) n0++;
                idx--;
            }
            while ((p = entry_pos(stage, kind, idx)) >= 0 && p >= *l && n_extra < 300) {
                if (kind || !mm2_game_skip_enemy(stage, idx)) extra[n_extra++] = -p;
                idx--;
            }
        }
    }
    int budget = free - SLOT_RESERVE - n0;
    if (budget < 0) budget = 0;
    s_dbg[0] = free; s_dbg[1] = n0; s_dbg[2] = n_extra; s_dbg[3] = budget; s_dbg[4] = right; s_dbg[5] = RAM(RAM_zright_enemies_index); s_dbg[6] = RAM(RAM_zleft_enemies_index);
    if (n_extra <= budget) return;
    qsort(extra, (size_t)n_extra, sizeof extra[0], cmp_int);      /* nearest first (right: ascending; left: -pos ascending) */
    if (right) *r = extra[budget] - 1;
    else *l = -extra[budget] + 1;
    s_stat[ST_RESERVE]++;
}

static int find_objects_hook(uint16_t addr) {
    (void)addr;
    if (g_mm2_view_width <= 256) { s_stat[ST_SPAWN_CLASSIC]++; return 0; }
    int l, r, cam = camera16();
    mm2_game_view(&l, &r);
    limit_window(&l, &r, cam, RAM(RAM_zcurrent_stage), (RAM(RAM_ztoward) & 0x40) != 0);
    if (r < cam + 255) r = cam + 255;
    if (l > cam) l = cam;
    POKE(0x08, (uint8_t)r);
    POKE(0x09, (uint8_t)(r >> 8));
    POKE(0x0A, (uint8_t)l);
    POKE(0x0B, (uint8_t)(l >> 8));
    s_stat[ST_SPAWN_WIDE]++;
    return 0;
}

static int slot_full_hook(uint16_t addr) {
    (void)addr;
    s_stat[ST_SLOT_FULL]++;
    if(mm2_coop_enabled()) {
        CycModRegs r;cyc_mod_regs(&r);
        unsigned short caller=(unsigned short)((RAM(0x100|(uint8_t)(r.s+1))|
            RAM(0x100|(uint8_t)(r.s+2))<<8)+1);
        mm2_coop_spawn_full(caller,RAM(RAM_aobject_pointer+(RAM(RAM_zsprites_pointer)&31)));
    }
    return 0;
}
static int coop_find_objects_hook(uint16_t addr) {
    (void)addr;return mm2_coop_spawn_find();
}

static int generate_enemy_hook(uint16_t addr) {
    (void)addr;
    CycModRegs regs;
    cyc_mod_regs(&regs);
    return mm2_game_skip_enemy(RAM(RAM_zcurrent_stage), regs.y);
}

/* ---- objects beyond the 4:3 picture ----
 *
 * Every on-screen decision of the object phases is made in the camera's 8-bit
 * frame: the enemy loop (bank $0E $925B) computes, for slot X, $2E = X - camera
 * (8 bits) and $2F = its high byte before dispatching the handler; a nonzero
 * $2F deletes the object (home _check_items_object_set_flags_common), the
 * mover (_run_check_object_vertical_bool_oob_move) deletes it outside
 * [8, $F8) of the camera, and every hit test compares 8-bit values that wrap
 * at 256.  An object in the margin would be deleted, or hit what stands 256
 * pixels away from it.
 *
 * While the widened view is on, an object inside it but near or beyond the
 * native picture runs its handler in its own frame: the camera ($1F/$20) is
 * placed so the object stands at $80, Mega Man's $2D and every weapon's
 * collision X are expressed against it (saturated to +-127: farther than any
 * hit box), and $2F is zero.  Everything the handler computes is then the
 * vanilla computation of an object in the middle of the screen: no deletion,
 * no wrapped comparison.  An object outside the widened view keeps the real
 * camera and is deleted as in the original.  The loop's continuation
 * restores the camera and the values; an object deep inside the picture
 * (48-207) is never touched, so the original frame's behavior is bit exact
 * there.  The weapon loop (home $DCD0) does the same per weapon. */

enum { NEAR_LO = 48, NEAR_HI = 208 };
enum { OBJ_SLOTS = 32, WEAPON_CX = 0x06E0 };
enum { FRAME_VISIBLE = 1, FRAME_LEAVING = 2 };

static struct {
    int active;
    uint8_t cam_lo, cam_hi, z2d, cam_set;
    int vcam;
    uint8_t cx[16];
    uint8_t context_set, context_lo, context_hi;
} s_e;                         /* the enemy handler running in its own frame */
static struct { int active; uint8_t cam_lo, cam_hi; } s_w;

static inline int obj16(int slot) { return RAM(RAM_aobject_screen + slot) << 8 | RAM(RAM_aobject_xcoord + slot); }
static inline int sat8(int d) { return 0x80 + (d < -127 ? -127 : d > 127 ? 127 : d); }
static inline int clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* The object is inside the widened view but not deep in the native picture. */
static int needs_frame(int slot) {
    if(mm2_coop_enabled())return mm2_coop_sim_contains(obj16(slot));
    if (!s_enabled || g_mm2_view_width <= 256) return 0;
    int e = obj16(slot), rel = e - camera16();
    if (rel >= NEAR_LO && rel < NEAR_HI) return 0;
    int wl, wr;
    mm2_game_view(&wl, &wr);
    return e >= wl && e <= wr;
}

static void set_camera(int cam) {
    POKE(RAM_zscreen_xcoord, (uint8_t)cam);
    POKE(RAM_zscreen_id, (uint8_t)(cam >> 8));
}

/* The slot's identity in the spawn tables ($0100 enemies, $0130 items), so a
 * slot reused by another entry is told from the object that was there. */
static int slot_tag(int k) {
    int j = k - 0x10;
    if (RAM(0x0100 + j) != 0xFF) return 0x100 | RAM(0x0100 + j);
    if (RAM(0x0130 + j) != 0xFF) return 0x200 | RAM(0x0130 + j);
    return 0x300;
}

/* What the original does to an object that left the screen
 * (_set_object_is_oob, home $EF8C): the flag's bit 7 clears and the spawn table
 * forgets it (an item that was not picked up keeps its respawn flag). */
static void delete_object(int k) {
    int j = k - 0x10;
    POKE(RAM_aobject_flag + k, (uint8_t)(RAM(RAM_aobject_flag + k) >> 1));
    if (RAM(0x0100 + j) != 0xFF) {
        POKE(0x0100 + j, 0xFF);
    } else if (RAM(0x0130 + j) != 0xFF) {
        POKE(0x0130 + j, 0xFF);
        POKE(0x0140 + RAM(0x0120 + j), RAM(0x06C0 + k));
    }
}

/* These sources follow the player. Only their spawn-table indices remain
 * fixed. Each pair names a source and the object that stops it at $9652.
 * M-445 falls through to that routine without a JMP. */
static const struct { uint8_t source, stop; } zones[] = {
    {0x03, 0x05}, {0x07, 0x09}, {0x1E, 0x20}, {0x37, 0x39}, {0x47, 0x4A}
};

static int is_zone_marker(int type) {
    for (size_t i = 0; i < sizeof zones / sizeof zones[0]; i++)
        if (zones[i].stop == type) return 1;
    return 0;
}

bool mm2_generator_bounds(int stage, int type, int idx, int *left, int *right) {
    int marker = 0;
    for (size_t i = 0; i < sizeof zones / sizeof zones[0]; i++)
        if (zones[i].source == type) marker = zones[i].stop;
    if (!marker || idx < 0 || idx >= 255 || mm2_world_bank_byte(stage, 0xB900 + idx) != type)
        return false;
    *left = -1;
    *right = 65536;
    for (int i = idx - 1; i >= 0; i--)
        if (mm2_world_bank_byte(stage, 0xB900 + i) == marker) {
            *left = entry_pos(stage, 0, i);
            break;
        }
    for (int i = idx + 1; i < 256; i++) {
        int pos = entry_pos(stage, 0, i);
        if (pos < 0) break;
        if (mm2_world_bank_byte(stage, 0xB900 + i) == marker) {
            *right = pos;
            break;
        }
    }
    return true;
}

/* Pipi retains a one-based egg index after the egg breaks. In the extra
 * travel time before the bird leaves, a pickup or even the zone stop can
 * reuse that slot. Return from the handler before its final clear unless
 * the live egg still points back to this bird. */
static int pipi_cleanup_hook(uint16_t addr) {
    (void)addr;
    if (mm2_coop_enabled() || g_mm2_view_width <= 256) return 0;
    CycModRegs r;
    cyc_mod_regs(&r);
    int egg = 0x0F + RAM(0x0110 + r.x);
    return egg < 0x10 || egg >= 0x20 || !(RAM(RAM_aobject_flag + egg) & 0x80) ||
           RAM(RAM_aobject_pointer + egg) != 0x3A || RAM(0x0110 + egg) != r.x;
}

/* Extend only the flight before the egg release. The AI still measures
 * the original distance to the player at $AC52. Map the incoming bird
 * and its attached egg from just beyond the wide edge to their original
 * positions before contact can occur. Shots use the same displacement. */
int mm2_pipi_entry_offset(int slot, int cam) {
    if (slot < 16 || slot >= 32 || !g_mm2_pipi_entry || !s_enabled || g_mm2_view_width <= 256 ||
        g_mm2_spawns != MM2_SPAWN_WIDENED || mm2_coop_enabled()) return 0;
    if (RAM(RAM_aobject_pointer + slot) == 0x3A) {
        int parent = RAM(0x0110 + slot);
        if (parent < 16 || parent >= 32 || RAM(0x0110 + parent) != slot - 15 ||
            !(RAM(RAM_aobject_flag + parent) & 0x80)) return 0;
        slot = parent;
    }
    if (RAM(RAM_aobject_pointer + slot) != 0x38 || RAM(0x04E0 + slot)) return 0;
    int side = (RAM(RAM_aobject_flag + slot) & 0x40) ? -1 : 1;
    int player = obj16(0), distance = side * (obj16(slot) - player);
    int start = cam + (side > 0 ? 248 : 8);
    int span = side * (start - player) - 48;
    if (distance <= 48 || span <= 0) return 0;
    int nx0;
    int left = mm2_view_left(cam, g_mm2_view_width, mm2_run_left(RAM(RAM_zstart_scrolling_mapset)),
                             mm2_run_right(RAM(RAM_zend_scrolling_mapset)), &nx0);
    int edge = side > 0 ? left + g_mm2_view_width + 16 : left - 16;
    int remaining = distance - 48;
    if (remaining > span) remaining = span;
    return (edge - start) * remaining / span;
}

static int enemy_begin_hook(uint16_t addr) {
    (void)addr;
    s_e.active = 0;
    s_e.context_set = 0;
    CycModRegs r;
    cyc_mod_regs(&r);
    int slot = r.x & 0x1F;
    mm2_coop_overflow_actor(slot);
    mm2_coop_enemy_begin(slot);
    if (slot < 0x10 || (!mm2_coop_enabled() && (!s_enabled || g_mm2_view_width <= 256))) return 0;
    int e = obj16(slot);
    if(mm2_coop_enabled() && mm2_coop_sim_contains(e)) {
        s_e.context_set=1;s_e.context_lo=RAM(RAM_zscreen_xcoord);s_e.context_hi=RAM(RAM_zscreen_id);
        set_camera(mm2_coop_sim_camera(e,camera16()));
        POKE(0x2E,(uint8_t)(e-camera16()));POKE(0x2F,(uint8_t)((e-camera16())>>8));
    }
    int rel = e - camera16(), native = rel >= 0 && rel < 256;
    int tag = slot_tag(slot);
    int type = RAM(RAM_aobject_pointer + slot), left, right;
    /* The wide table cursor can pass a one-shot stop, reverse and spawn
     * another source without crossing the stop again. A full actor pool
     * can also lose the stop entirely. Check the original camera every
     * turn, independently of the source's moving X and travel direction. */
    if (!mm2_coop_enabled() && (tag >> 8) == 1 &&
        mm2_generator_bounds(RAM(RAM_zcurrent_stage), type, tag & 255, &left, &right) &&
        (camera16() <= left || camera16() + 255 >= right)) {
        if (!RAM(0x0620 + slot) && !native) {
            int wl, wr;
            mm2_game_view(&wl, &wr);
            if (e >= wl && e <= wr) {
                s_dtag[slot] = (uint16_t)tag;
                s_dstate[slot] = D_DORMANT;
                return 0;
            }
        }
        delete_object(slot);
        s_dstate[slot] = D_SKIP;
        return 0;
    }
    if (s_dstate[slot] == D_NONE || s_dtag[slot] != tag) {
        /* first sight of this object: with the original spawn timing it waits,
         * drawn and frozen, until the original window would have created it */
        s_dtag[slot] = (uint16_t)tag;
        s_dstate[slot] = !mm2_coop_enabled() && is_zone_marker(type) && !native ? D_DORMANT : D_ACTIVE;
        if (s_dstate[slot] == D_DORMANT) s_stat[ST_DORMANT]++;
    }
    if (s_dstate[slot] == D_DORMANT) {
        int wl, wr;
        mm2_game_view(&wl, &wr);
        if (native) { s_dstate[slot] = D_ACTIVE; s_stat[ST_ACTIVATED]++; }
        else if (e < wl || e > wr) { delete_object(slot); s_dstate[slot] = D_SKIP; return 0; }
        else return 0;                      /* stays frozen: dispatch is redirected */
    }
    if (s_dstate[slot] != D_ACTIVE) return 0;
    int entry_offset = mm2_pipi_entry_offset(slot, camera16());
    int visible = entry_offset || needs_frame(slot);
    if (!visible && (native || mm2_coop_enabled())) return 0;
    /* The object runs its handler under the widened view.  Mover: the camera is placed on it for the mover's
     * on-screen test only (mover_begin_hook).  Beyond the native picture its 8-bit values are wrong (they wrap
     * and $2F deletes it), so there they are replaced by an object-centred frame; inside the picture they are
     * left alone, because handlers do use them as screen positions (the pipi bird waits for the screen edge). */
    int mm = obj16(0), margin = !native;
    s_e.z2d = RAM(0x2D);
    if(s_e.context_set)POKE(0x2D,(uint8_t)(mm-camera16()));
    int e8 = (e - camera16()) & 0xFF;                 /* $2E as the original computes it */
    /* $EEBA and $EFB3 test contact BEFORE retiring an off-screen actor.
     * Preserve its real high byte and mover so it can still leave. Keep
     * the player and shots a half-page away in the 8-bit hit tests. */
    if (!visible) POKE(0x2D, (uint8_t)(e8 ^ 0x80));
    for (int k = 2; k <= 9; k++) {
        s_e.cx[k] = RAM(WEAPON_CX + k);
        int d = obj16(k) - (e + entry_offset);
        int v;
        if (!visible) v = e8 ^ 0x80;
        else if (margin) v = sat8(d);
        else if (d >= 0x40 || d <= -0x40 || e8 + d < 0 || e8 + d > 255) v = e8 >= 0x80 ? e8 - 0x80 : e8 + 0x80;   /* out of reach */
        else v = e8 + d;
        POKE(WEAPON_CX + k, (uint8_t)v);
    }
    s_e.vcam = e - 0x80;       /* the camera is placed here only inside the mover's on-screen test */
    s_e.cam_set = 0;
    if (visible && margin) {
        POKE(0x2D, (uint8_t)sat8(mm - e));
        POKE(0x2E, 0x80);
        POKE(0x2F, 0);
    }
    s_e.active = visible ? FRAME_VISIBLE : FRAME_LEAVING;
    s_stat[ST_FRAMES_ENEMY]++;
    return 0;
}

/* `jmp ($0008)` into the handler: a frozen preview (or an object just
 * deleted) gets an RTS instead (home $CC76, the end of _init_sprites). */
static int enemy_dispatch_hook(uint16_t addr) {
    (void)addr;
    CycModRegs r;
    cyc_mod_regs(&r);
    int slot = r.x & 0x1F;
    if(mm2_coop_overflow_wait(slot)){POKE(0x08,0x76);POKE(0x09,0xCC);return 0;}
    /* Anko's invisible Shrink source starts its cooldown even when the child
     * allocation fails. Keep a due release pending until there is space;
     * ordinary countdown frames still run exactly once. No AI/RNG ran yet. */
    if(mm2_coop_enabled() && slot>=16 && RAM(RAM_aobject_pointer+slot)==0x02 &&
        !RAM(0x04E0+slot) && !free_enemy_slots()) {
        int children=0;
        for(int k=16;k<32;k++)if((RAM(RAM_aobject_flag+k)&128) && RAM(RAM_aobject_pointer+k)==1)children++;
        /* Its original limit is two live Shrinks. At that limit no allocation
         * is due, and the native longer cooldown must still start normally. */
        if(children<2){POKE(0x08,0x76);POKE(0x09,0xCC);return 0;}
    }
    if (s_enabled && g_mm2_view_width > 256 && slot >= 0x10 &&
        (s_dstate[slot] == D_DORMANT || s_dstate[slot] == D_SKIP)) {
        POKE(0x08, 0x76);
        POKE(0x09, 0xCC);
        if (s_dstate[slot] == D_SKIP) s_dstate[slot] = D_NONE;
    }
    return 0;
}

void mm2_game_actor_abort(void) {
    if (s_e.active) {
        if (s_e.cam_set) { POKE(RAM_zscreen_xcoord, s_e.cam_lo); POKE(RAM_zscreen_id, s_e.cam_hi); s_e.cam_set = 0; }
        if(s_e.context_set) {
            POKE(RAM_zscreen_xcoord,s_e.context_lo);POKE(RAM_zscreen_id,s_e.context_hi);s_e.context_set=0;
        }
        POKE(0x2D, s_e.z2d);
        for (int k = 2; k <= 9; k++) POKE(WEAPON_CX + k, s_e.cx[k]);
        s_e.active = 0;
    }
    s_e.context_set=s_e.cam_set=0;
}
static int enemy_next_hook(uint16_t addr) {
    mm2_game_actor_abort();
    mm2_coop_enemy_end();
    return mm2_coop_overflow_next(addr);
}

/* The mover (_run_check_object_vertical_bool_oob_move, home $EEEF) deletes an object whose X is outside
 * [8, $F8) of the camera, in two blocks (moving left $EF43, right $EF75), each `SEC; LDA x,X; SBC $1F; STA $08;
 * LDA screen,X; SBC $20; BNE oob; ...`.  For an enemy handler running in its own frame the camera is placed on
 * the object for exactly that block (the BNE is the only way out of it that skips the restore, and it is
 * not taken); the rest of the handler sees the real camera, so what it spawns at "the screen edge" (the pipi
 * generator's birds, the anko lamp's children) is placed at the real edge. */
static int mover_begin_hook(uint16_t addr) {
    (void)addr;
    if (s_e.active != FRAME_VISIBLE || s_e.cam_set) return 0;
    s_e.cam_lo = RAM(RAM_zscreen_xcoord);
    s_e.cam_hi = RAM(RAM_zscreen_id);
    /* the object's place NOW: a handler may have moved it since the loop began (the pipi generator
     * jumps to Mega Man's column before it calls the mover) */
    CycModRegs r;
    cyc_mod_regs(&r);
    int slot = r.x & 0x1F;
    if (slot >= 0x10) s_e.vcam = obj16(slot) - 0x80;
    set_camera(s_e.vcam);
    s_e.cam_set = 1;
    return 0;
}

static int mover_end_hook(uint16_t addr) {
    (void)addr;
    if (!s_e.active || !s_e.cam_set) return 0;
    POKE(RAM_zscreen_xcoord, s_e.cam_lo);
    POKE(RAM_zscreen_id, s_e.cam_hi);
    s_e.cam_set = 0;
    return 0;
}

static int weapon_begin_hook(uint16_t addr) {
    (void)addr;
    s_w.active = 0;
    CycModRegs r;
    cyc_mod_regs(&r);
    int slot = r.x & 0x0F;
    if (!needs_frame(slot)) return 0;
    s_w.cam_lo = RAM(RAM_zscreen_xcoord);
    s_w.cam_hi = RAM(RAM_zscreen_id);
    set_camera(obj16(slot) - 0x80);
    s_w.active = 1;
    s_stat[ST_FRAMES_WEAPON]++;
    return 0;
}

static int weapon_next_hook(uint16_t addr) {
    (void)addr;
    if (!s_w.active) return 0;
    POKE(RAM_zscreen_xcoord, s_w.cam_lo);
    POKE(RAM_zscreen_id, s_w.cam_hi);
    /* the weapon's collision X as the original frame has it (the enemy phase
     * rewrites it per enemy where an enemy runs in its own frame) */
    int slot = RAM(RAM_zsprites_pointer) & 0x0F;
    POKE(WEAPON_CX + slot, (uint8_t)clamp8(obj16(slot) - camera16()));
    s_w.active = 0;
    return 0;
}

/* ---- standing on a platform (engine/check_stand_object.asm $8CF4) ----
 * Mega Man's and the platform's X are both taken against the 8-bit camera; a
 * platform beyond the picture wraps and may stand 256 pixels from Mega Man.
 * For a platform outside [0, 256) the camera is placed on Mega Man (or, for one
 * 128 or more pixels away, so that it cannot match) for the one subtraction. */
static struct { int active; uint8_t cam_lo, cam_hi; } s_s;

static int stand_begin(int slot) {
    s_s.active = 0;
    if (!mm2_coop_enabled() && (!s_enabled || g_mm2_view_width <= 256)) return 0;
    int p = obj16(slot), mm = obj16(0), rel = p - camera16();
    if (!mm2_coop_enabled() && rel >= 0 && rel < 256) return 0;
    s_s.cam_lo = RAM(RAM_zscreen_xcoord);
    s_s.cam_hi = RAM(RAM_zscreen_id);
    int d = p - mm;
    POKE(0x08, 0x80);
    set_camera(d > -128 && d < 128 ? mm - 0x80 : p - 0xFF);
    s_s.active = 1;
    s_stat[ST_STAND_FRAMES]++;
    return 0;
}

/* an enemy-slot platform: $0470,X (X 0-15) */
static int stand_a_hook(uint16_t addr) {
    (void)addr;
    CycModRegs r;
    cyc_mod_regs(&r);
    return stand_begin(0x10 + (r.x & 0x0F));
}

/* an Item-1/2/3 platform: $0462,X (weapon slots 2-4, the loop at $8D86) */
static int stand_c_hook(uint16_t addr) {
    (void)addr;
    CycModRegs r;
    cyc_mod_regs(&r);
    return stand_begin(2 + (r.x & 0x03));
}

static int stand_b_hook(uint16_t addr) {
    (void)addr;
    if (!s_s.active) return 0;
    POKE(RAM_zscreen_xcoord, s_s.cam_lo);
    POKE(RAM_zscreen_id, s_s.cam_hi);
    s_s.active = 0;
    return 0;
}
/* CIRAM belongs to the actual native camera, even when an AI/mover/standing
 * test spans NMI while borrowing a temporary horizontal reference frame. */
int mm2_coop_native_camera(void) {
    if(s_e.active&&s_e.context_set)return (s_e.context_hi<<8)|s_e.context_lo;
    if(s_e.active&&s_e.cam_set)return (s_e.cam_hi<<8)|s_e.cam_lo;
    if(s_w.active)return (s_w.cam_hi<<8)|s_w.cam_lo;
    if(s_s.active)return (s_s.cam_hi<<8)|s_s.cam_lo;
    return camera16();
}

/* The marker's own removal (`$9652`: delete every object of type $00).  An object the original window
 * would create AFTER the marker (a later table entry going right, an earlier one going left) does not exist
 * yet in the original, so the marker must not remove it: the wide window created it in the same frame.  For
 * the routine's duration those objects get a type no marker names ($FF), then get theirs back ($9666). */
static uint8_t s_zr_type[32], s_zr_n;
static int zone_remove_begin_hook(uint16_t addr) {
    (void)addr;
    s_zr_n = 0;
    if (!mm2_coop_enabled() && (!s_enabled || g_mm2_view_width <= 256)) return 0;
    CycModRegs r;
    cyc_mod_regs(&r);
    int x = r.x & 0x1F;
    if (x < 0x10) return 0;
    int mtag = RAM(0x0100 + x - 0x10), right = (RAM(RAM_ztoward) & 0x40) != 0, t = RAM(0x00);
    if (mtag == 0xFF) return 0;
    Mm2SimRect rect[MM2_COOP_SEATS];int nr=mm2_coop_sim_rects(rect),marker=obj16(x);
    for (int k = 0x10; k < 0x20; k++) {
        if (k == x || !(RAM(RAM_aobject_flag + k) & 0x80) || RAM(RAM_aobject_pointer + k) != t) continue;
        int tag = RAM(0x0100 + k - 0x10);
        if(mm2_coop_enabled()) {
            int protect=0,e=obj16(k);
            for(int v=0;v<nr;v++)if(e>=rect[v].left && e<=rect[v].right &&
                (marker<rect[v].left || marker>rect[v].right))protect=1;
            if(!protect)continue;
        } else if (tag == 0xFF || !(right ? tag > mtag : tag < mtag)) continue;
        s_zr_type[k] = (uint8_t)(t+1);
        POKE(RAM_aobject_pointer + k, 0xFF);
        s_zr_n |= 1;
        s_stat[ST_ZONE_PROTECT]++;
    }
    return 0;
}

static int zone_remove_end_hook(uint16_t addr) {
    (void)addr;
    if (!s_zr_n) return 0;
    for (int k = 0x10; k < 0x20; k++)
        if (RAM(RAM_aobject_pointer + k) == 0xFF && s_zr_type[k] && (RAM(RAM_aobject_flag + k) & 0x80)) {
            POKE(RAM_aobject_pointer + k, (uint8_t)(s_zr_type[k]-1));
            s_zr_type[k] = 0;
        }
    s_zr_n = 0;
    return 0;
}

static int s_sim_reset;

static int init_checkpoint_hook(uint16_t addr) {
    (void)addr;
    mm2_world_reset();
    mm2_coop_spawn_reset();
    s_sim_reset = 1;          /* a stage start or respawn takes the window's width again */
    return 0;
}

static const char *SITES[] = {
    "mm2.coop.enemies-loop", "mm2.coop.world-allocate", "mm2.coop.world-count",
    "mm2.coop.world-clean",
    "mm2.coop.find-objects",
    "mm2.widescreen.enemy-dispatch-a", "mm2.widescreen.enemy-dispatch-b", "mm2.widescreen.enemy-dispatch-c",
    "mm2.widescreen.stand-a", "mm2.widescreen.stand-b", "mm2.widescreen.stand-c", "mm2.widescreen.stand-d",
    "mm2.widescreen.slot-full", "mm2.widescreen.mover-l", "mm2.widescreen.mover-l-end", "mm2.widescreen.mover-r", "mm2.widescreen.mover-r-end",
    "mm2.widescreen.zone-remove", "mm2.widescreen.zone-remove-end", "mm2.widescreen.pipi-cleanup",
    "mm2.widescreen.find-objects", "mm2.widescreen.enemy-a",  "mm2.widescreen.enemy-b",  "mm2.widescreen.enemy-next-a",
    "mm2.widescreen.enemy-next-b", "mm2.widescreen.weapon-a", "mm2.widescreen.weapon-b", "mm2.widescreen.weapon-next",
};

/* Which game-logic hook sites are on.  Widened spawns change the game's logic through them.  "4:3 spawns" runs the
 * stock simulation: none of them, so the guest's RAM, CPU and hardware state are the stock game's (the objects
 * beyond the original window are drawn host side, mm2_ws_preview.c).  The scene and sprite observers are on in both. */
static int s_sites_on = -1;
static void sync_sites(void) {
    int on = (s_enabled && g_mm2_spawns == MM2_SPAWN_WIDENED) || mm2_coop_enabled();
    if (on == s_sites_on) return;
    s_sites_on = on;
    s_e.active = s_w.active = s_s.active = 0;
    s_zr_n = 0;
    memset(s_dstate, 0, sizeof s_dstate);
    nes_mod_set_function_hook_enabled("mm2.widescreen.init-checkpoint",s_enabled || mm2_coop_enabled());
    for (size_t i = 0; i < sizeof SITES / sizeof SITES[0]; i++) nes_mod_set_function_hook_enabled(SITES[i], on);
}

/* The simulation width: the widest window since the stage start or respawn (see mm2_ws.h).  With 4:3 spawns the
 * simulation does not depend on it; it is only the window the previews and the view are drawn for. */
void mm2_game_frame_begin(int window_width) {
    sync_sites();
    if (!s_enabled) { g_mm2_view_width = 256; s_sim_reset = 0; mm2_preview_clear(); return; }
    if(mm2_net_sealed()){g_mm2_view_width=mm2_coop_simulation_width();s_sim_reset=0;mm2_preview_update();return;}
    if (g_mm2_spawns == MM2_SPAWN_CLASSIC) g_mm2_view_width = window_width;
    else if (s_sim_reset || window_width > g_mm2_view_width) g_mm2_view_width = window_width;
    s_sim_reset = 0;
    mm2_preview_update();
}

/* ---- save record: what the hooks keep between frames, so a loaded state continues exactly ---- */
typedef struct {
    uint32_t version;
    int32_t  sim_width;
    uint8_t  sim_reset, scene, pad[2];
    uint8_t  dstate[32];
    uint16_t dtag[32];
    uint8_t  e_active, w_active, s_active, pad2;
    uint8_t  e_cam_lo, e_cam_hi, e_z2d, e_cam_set;
    int32_t  e_vcam;
    uint8_t  e_cx[16];
    uint8_t  e_context_set, e_context_lo, e_context_hi, pad4;
    uint8_t  w_cam_lo, w_cam_hi, s_cam_lo, s_cam_hi;
    uint8_t  zr_type[32], zr_n, pad3[3];
} GameRecord;
enum { GAME_RECORD_VERSION = 4 };

static int game_save(uint8_t *data, int cap) {
    if (cap < (int)sizeof(GameRecord)) return -1;
    GameRecord g;
    memset(&g, 0, sizeof g);
    g.version = GAME_RECORD_VERSION;
    g.sim_width = g_mm2_view_width;
    g.sim_reset = (uint8_t)s_sim_reset;
    g.scene = (uint8_t)mm2_scene_get();
    memcpy(g.dstate, s_dstate, sizeof g.dstate);
    memcpy(g.dtag, s_dtag, sizeof g.dtag);
    g.e_active = (uint8_t)s_e.active; g.e_cam_lo = s_e.cam_lo; g.e_cam_hi = s_e.cam_hi; g.e_z2d = s_e.z2d; g.e_cam_set = s_e.cam_set; g.e_vcam = s_e.vcam;
    memcpy(g.e_cx, s_e.cx, sizeof g.e_cx);
    g.e_context_set=s_e.context_set;g.e_context_lo=s_e.context_lo;g.e_context_hi=s_e.context_hi;
    g.w_active = (uint8_t)s_w.active; g.w_cam_lo = s_w.cam_lo; g.w_cam_hi = s_w.cam_hi;
    g.s_active = (uint8_t)s_s.active; g.s_cam_lo = s_s.cam_lo; g.s_cam_hi = s_s.cam_hi;
    memcpy(g.zr_type, s_zr_type, sizeof g.zr_type); g.zr_n = s_zr_n;
    memcpy(data, &g, sizeof g);
    return (int)sizeof g;
}
static int game_validate(const uint8_t *data, int len) {
    uint32_t version;
    if (len != (int)sizeof(GameRecord)) return 0;      /* a state from an earlier layout: re-derive */
    memcpy(&version, data, sizeof version);
    return version == GAME_RECORD_VERSION;
}
static int game_accept(const uint8_t *data, int len) { (void)data; (void)len; return 1; }
static int game_load(const uint8_t *data, int len) {
    memset(s_dstate, 0, sizeof s_dstate);
    memset(s_dtag, 0, sizeof s_dtag);
    memset(&s_e, 0, sizeof s_e);
    memset(&s_w, 0, sizeof s_w);
    memset(&s_s, 0, sizeof s_s);
    s_sim_reset = 1;
    mm2_scene_set(0);
    memset(s_zr_type, 0, sizeof s_zr_type);
    s_zr_n = 0;
    if (!len || !game_validate(data, len)) return 1;
    GameRecord g;
    memcpy(&g, data, sizeof g);
    g_mm2_view_width = g.sim_width < 256 ? 256 : g.sim_width;
    s_sim_reset = g.sim_reset;
    mm2_scene_set(g.scene);
    memcpy(s_dstate, g.dstate, sizeof g.dstate);
    memcpy(s_dtag, g.dtag, sizeof g.dtag);
    s_e.active = g.e_active; s_e.cam_lo = g.e_cam_lo; s_e.cam_hi = g.e_cam_hi; s_e.z2d = g.e_z2d; s_e.cam_set = g.e_cam_set; s_e.vcam = g.e_vcam;
    memcpy(s_e.cx, g.e_cx, sizeof s_e.cx);
    s_e.context_set=g.e_context_set;s_e.context_lo=g.e_context_lo;s_e.context_hi=g.e_context_hi;
    s_w.active = g.w_active; s_w.cam_lo = g.w_cam_lo; s_w.cam_hi = g.w_cam_hi;
    s_s.active = g.s_active; s_s.cam_lo = g.s_cam_lo; s_s.cam_hi = g.s_cam_hi;
    memcpy(s_zr_type, g.zr_type, sizeof s_zr_type); s_zr_n = g.zr_n;
    return 1;
}

void mm2_game_configure(int enabled) {
    s_enabled = enabled;
    s_e.active = s_w.active = s_s.active = 0;
    memset(s_dstate, 0, sizeof s_dstate);
    s_sites_on = -2;                          /* force the next sync to set every site */
    for (size_t i = 0; i < sizeof SITES / sizeof SITES[0]; i++) nes_mod_set_function_hook_enabled(SITES[i], 0);
    s_sites_on = -1;
    sync_sites();
    nes_mod_set_function_hook_enabled("mm2.widescreen.init-checkpoint", enabled || mm2_coop_enabled());
    if (!enabled) mm2_preview_clear();
}

int mm2_game_json(char *buf, int cap) {
    int used = 0, margin = 0, cam = camera16();
    for (int k = 0x10; k < 0x20; k++) {
        if (!(RAM(RAM_aobject_flag + k) & 0x80)) continue;
        used++;
        int rel = (RAM(RAM_aobject_screen + k) << 8 | RAM(RAM_aobject_xcoord + k)) - cam;
        if (rel < 0 || rel >= 256) margin++;
    }
    char ds[17], fl[17];
    for (int k = 0; k < 16; k++) { ds[k] = (char)('0' + s_dstate[0x10 + k]); fl[k] = RAM(RAM_aobject_flag + 0x10 + k) & 0x80 ? 'x' : '.'; }
    ds[16] = fl[16] = 0;
    int full16 = s_slots_hist[16], mx = 0;
    for (int i = 0; i <= 16; i++) if (s_slots_hist[i]) mx = i;
    int n = snprintf(buf, (size_t)cap,
                     "\"dstate\":\"%s\",\"dflag\":\"%s\",\"enemy_slots\":%d,\"enemy_margin\":%d,\"slots_max\":%d,\"frames_16_of_16\":%d,\"dormant_total\":%llu,"
                     "\"activated\":%llu,\"slot_full_events\":%llu,\"reserve_frames\":%llu,\"stand_frames\":%llu,\"damage_near\":%llu,\"damage_far\":%llu,",
                     ds, fl, used, margin, mx, full16, (unsigned long long)s_stat[ST_DORMANT], (unsigned long long)s_stat[ST_ACTIVATED],
                     (unsigned long long)s_stat[ST_SLOT_FULL], (unsigned long long)s_stat[ST_RESERVE],
                     (unsigned long long)s_stat[ST_STAND_FRAMES], (unsigned long long)s_stat[ST_DAMAGE_NEAR],
                     (unsigned long long)s_stat[ST_DAMAGE_FAR]);
    n += snprintf(buf + n, (size_t)(cap - n), "\"fo\":[%d,%d,%d,%d,%d,%d,%d],", s_dbg[0], s_dbg[1], s_dbg[2], s_dbg[3], s_dbg[4], s_dbg[5], s_dbg[6]);
    n += mm2_coop_spawn_json(buf+n,cap-n);
    n += snprintf(buf+n,(size_t)(cap-n),",");
    n += mm2_coop_overflow_json(buf+n,cap-n);
    n += snprintf(buf+n,(size_t)(cap-n),",");
    return n + snprintf(buf + n, (size_t)(cap - n), "\"hits_native\":%llu,\"hits_margin\":%llu,\"weapon_margin_frames\":%llu,\"kills_native\":%llu,\"kills_margin\":%llu,\"spawn_wide\":%llu,\"spawn_classic\":%llu,\"enemy_frames\":%llu,\"weapon_frames\":%llu,\"zone_protect\":%llu,\"pv_scopes\":%llu,\"pv_entries\":%llu,\"pv_failures\":%llu,\"pv_parts\":%d",
                    (unsigned long long)s_stat[ST_HIT_NATIVE], (unsigned long long)s_stat[ST_HIT_MARGIN], (unsigned long long)s_stat[ST_WEAPON_MARGIN], (unsigned long long)s_stat[ST_KILL_NATIVE], (unsigned long long)s_stat[ST_KILL_MARGIN], (unsigned long long)s_stat[ST_SPAWN_WIDE], (unsigned long long)s_stat[ST_SPAWN_CLASSIC],
                    (unsigned long long)s_stat[ST_FRAMES_ENEMY], (unsigned long long)s_stat[ST_FRAMES_WEAPON], (unsigned long long)s_stat[ST_ZONE_PROTECT], (unsigned long long)mm2_preview_stat(0), (unsigned long long)mm2_preview_stat(1), (unsigned long long)mm2_preview_stat(2), g_mm2_previews.count);
}

void mm2_game_register(void) {
    mm2_coop_spawn_register();
    if (!nes_mod_register_function_entry_plugin("mm2.game.enemy-spawn", 0xD753, generate_enemy_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.coop.find-objects", 0xD658, coop_find_objects_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.find-objects", 0xD670, find_objects_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.init-checkpoint", 0xC4CD, init_checkpoint_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.enemy-dispatch-a", 0x9296, enemy_dispatch_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.enemy-dispatch-b", 0x92D5, enemy_dispatch_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.enemy-dispatch-c", 0x92E4, enemy_dispatch_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.pipi-cleanup", 0xAC85, pipi_cleanup_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.zone-remove", 0x9652, zone_remove_begin_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.zone-remove-end", 0x9666, zone_remove_end_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.stand-a", 0x8D23, stand_a_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.stand-b", 0x8D2B, stand_b_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.stand-c", 0x8D8A, stand_c_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.stand-d", 0x8D92, stand_b_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.slot-full", 0xDA4D, slot_full_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.mover-l", 0xEF43, mover_begin_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.mover-l-end", 0xEF52, mover_end_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.mover-r", 0xEF75, mover_begin_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.mover-r-end", 0xEF84, mover_end_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.enemy-a", 0x9283, enemy_begin_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.enemy-b", 0x92BA, enemy_begin_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.enemy-next-a", 0x9299, enemy_next_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.enemy-next-b", 0x92E7, enemy_next_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.weapon-a", 0xDCDD, weapon_begin_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.weapon-b", 0xDCF7, weapon_begin_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.weapon-next", 0xDCE9, weapon_next_hook) ||
        !nes_mod_register_savestate_hook("mm2.widescreen.game", game_save, game_load) ||
        !nes_mod_register_savestate_validator("mm2.widescreen.game", game_accept))
        fprintf(stderr, "[Widescreen] Failed to register the game hooks\n");
    nes_mod_set_function_hook_enabled("mm2.game.enemy-spawn", 1);
}
