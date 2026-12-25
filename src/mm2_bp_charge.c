/*
 * mm2_bp_charge.c - the Mega Man 4 charged Mega Buster in Mega Man 2.
 *
 * Counting, flashing and firing follow Mega Man 4's own routines (prelude
 * 3C:804A, fire routine 3C:8CCC) with the constants read from the player's
 * image; the shots are Mega Man 2 weapon objects (a lemon's object id, so the
 * game moves, collides and deletes them) that this module steers each frame
 * and draws with Mega Man 4's sprites at the object-begin site.
 *
 *   hold B (buster only)  counter 1, 2, ... ; flashes from $20; a half shot on
 *                         release at >= $20, a full shot at >= $5C (92 frames)
 *   half shot             a lemon's damage, MM4's 16x16 ball
 *   full shot             3x damage (as MM2's own Atomic Fire at full charge),
 *                         passes through what it kills, MM4's forming/flying art
 *
 * See docs/BACKPORTS.md for the damage mapping.
 */
#include "mm2_bp.h"
#include "mm2_coop.h"
#include "mm2_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- donor locations (payload offsets) ---- */
enum {
    D_FLASH1 = 0x7926D, D_FLASH2 = 0x7927D, D_FLASH3 = 0x7928D,   /* palette flash tables, 3 x 16 (bank 3C $926D...) */
    CH_HALF_AT = 0x20, CH_FULL_AT = 0x5C, CH_LOOP_AT = 0x64,
};
static const uint8_t MM4_NORMAL[3] = { 0x0F, 0x2C, 0x11 };

/* The shot's 6 tiles get CHR tile ids per frame from the shared allocator (mm2_bp_tiles.c, keys MM2_TK_CHARGE...): ids no
 * other sprite of the page uses, chosen at the frame's end when the page is final.  The shot is drawn with
 * placeholders and its OAM entries and wide parts are retiled then. */

enum { KIND_NONE = 0, KIND_HALF = 1, KIND_FULL = 2 };
typedef struct { uint8_t kind, age, dir, anim, frame, tick; } Shot;

typedef struct {
    uint8_t counter;
    uint8_t flashing;          /* the palette is ours */
    uint8_t pending;           /* released during a slide: the counter value to fire when it ends (0 none) */
    uint8_t keep_slot, keep_flag, keep_valid;
    uint16_t keep_hp;
    Shot    shot[5];           /* by object slot (2-4 used) */
} Charge;
static Charge s_players[MM2_COOP_SEATS];
#define C (s_players[mm2_coop_seat()])
int mm2_charge_kind(int slot) { return slot >= 2 && slot <= 4 ? C.shot[slot].kind : 0; }
int mm2_charge_counter(void) { return C.counter; }
int mm2_charge_counter_for(int seat) { return seat>=0&&seat<MM2_COOP_SEATS?s_players[seat].counter:0; }
static int s_on;
static uint64_t s_stat[8];
enum { ST_HALF, ST_FULL, ST_NOFIRE, ST_PASS, ST_DESTROYED, ST_CANCEL };

/* ---- data read from the donor ---- */
static uint8_t s_flash[3][16];
static uint8_t s_normal[3];

enum { SID_FIRST = 0x31, SID_COUNT = 7, MAXP = 8 };
typedef struct { int n; int8_t dy[2][MAXP], dx[2][MAXP]; uint8_t tile[MAXP], attr[MAXP]; } SprDef;   /* [0] left, [1] right */
typedef struct { uint8_t last, dur, spr[8]; } AnimRec;
static SprDef  s_spr[SID_COUNT];
static AnimRec s_anim[3];                     /* 0 forming $20, 1 flying $23, 2 half $21 */
static uint8_t s_speed[6];
static uint8_t s_pix[6][16];
static const uint8_t TILE_OF_SLOT[6] = { 0x65, 0x64, 0x63, 0x66, 0x39, 0x49 };

/* Mega Man 4's shot art.
 * animation record: ptr lo 0D:$BE00+anim, hi 0D:$BF00+anim -> [last frame][duration][sprite id...]
 * sprite def:       ptr lo 0D:$B800+sid,  hi 0D:$BA00+sid  -> [parts-1][offset index][(tile, attr)...]
 * offsets:          ptr lo 0D:$BC00+i, hi 0D:$BD00+i (i = offset index + 1 facing right) -> (dy, dx) pairs
 * Bank $0C is at $8000 and $0D at $A000 while Mega Man 4 draws. */
static uint8_t b_(unsigned addr) { return mm4_byte(addr < 0xA000 ? 0x0C : 0x0D, addr); }
static unsigned ptr_at(unsigned lo, unsigned hi, unsigned i) { return mm4_byte(0x0D, lo + i) | (unsigned)mm4_byte(0x0D, hi + i) << 8; }

static int load_data(void) {
    if (!g_mm4.prg) return 0;
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 16; i++) s_flash[k][i] = g_mm4.prg[(k == 0 ? D_FLASH1 : k == 1 ? D_FLASH2 : D_FLASH3) + i];
    if (!(s_flash[0][0] == 0x0F && s_flash[1][0] == 0x2C && s_flash[2][0] == 0x11)) return 0;   /* step 0 = MM4's normal body colours */
    for (int s = 0; s < SID_COUNT; s++) {
        unsigned d = ptr_at(0xB800, 0xBA00, (unsigned)(SID_FIRST + s));
        SprDef *sd = &s_spr[s];
        memset(sd, 0, sizeof *sd);
        sd->n = b_(d) + 1;
        unsigned oi = b_(d + 1);
        if (sd->n > MAXP) return 0;
        for (int i = 0; i < sd->n; i++) { sd->tile[i] = b_(d + 2 + 2 * (unsigned)i); sd->attr[i] = b_(d + 3 + 2 * (unsigned)i); }
        for (int side = 0; side < 2; side++) {
            unsigned o = ptr_at(0xBC00, 0xBD00, oi + (unsigned)side);
            for (int i = 0; i < sd->n; i++) {
                sd->dy[side][i] = (int8_t)b_(o + 2 * (unsigned)i);
                sd->dx[side][i] = (int8_t)b_(o + 2 * (unsigned)i + 1);
            }
        }
    }
    static const uint8_t anims[3] = { 0x20, 0x23, 0x21 };
    for (int a = 0; a < 3; a++) {
        unsigned r = ptr_at(0xBE00, 0xBF00, anims[a]);
        s_anim[a].last = b_(r) & 0x7F;
        s_anim[a].dur = b_(r + 1);
        for (unsigned i = 0; i <= s_anim[a].last && i < 8; i++) s_anim[a].spr[i] = b_(r + 2 + i);
    }
    for (int i = 0; i < 6; i++) s_speed[i] = mm4_byte(0x3A, 0x88C3 + (unsigned)i);       /* AI speed per forming frame */
    for (int i = 0; i < 6; i++) {
        for (int k = 0; k < 16; k++) s_pix[i][k] = mm4_byte(0x00, 0x8000 + 16u * TILE_OF_SLOT[i] + (unsigned)k);
        mm2_tp_define(MM2_TK_CHARGE + i, s_pix[i]);
    }
    /* sanity against the facts the design rests on */
    return s_anim[0].last == 5 && s_anim[0].dur == 1 && s_anim[0].spr[0] == 0x31 && s_anim[1].last == 2 && s_anim[2].spr[0] == 0x32 &&
           s_speed[3] == 12 && s_speed[5] == 5 && s_spr[1].n == 4 && s_spr[4].n == 6 && s_spr[5].n == 7 && s_spr[6].n == 7;
}

/* ---- sounds (Mega Man 4's own driver, mm2_bp_audio.c) ---- */
static int s_last_counters[MM2_COOP_SEATS];
#define s_last_counter (s_last_counters[mm2_coop_seat()])
static void fire_sound(int kind) { if (g_bp.charge_sound) mm2_audio_play(kind == KIND_FULL ? 0x3D : 0x21); }
static void charge_sound(int counter) {     /* $22 at counter $32, then $27 each time the $5C-$63 loop wraps */
    if (g_bp.charge_sound) {
        if (counter == 0x32 && s_last_counter != 0x32) mm2_audio_play(0x22);
        if (counter == CH_FULL_AT && s_last_counter == CH_LOOP_AT - 1) mm2_audio_play(0x27);
    }
    s_last_counter = counter;
}

/* ---- the palette (sprite palette 0, colours 1-3 at $0367-$0369) ---- */
static void read_normal(void) {
    for (int k = 0; k < 3; k++) s_normal[k] = cyc_mod_peek((uint16_t)(0xD302 + 1 + k));   /* weapon_palette_table[buster] */
}
static void palette_set(const uint8_t c[3]) {
    for (int k = 0; k < 3; k++) POKE((uint16_t)(A_palette + 0x11 + k), c[k]);
}
static void palette_normal(void) {
    if (!C.flashing) return;
    read_normal();
    palette_set(s_normal);
    C.flashing = 0;
}
static void palette_step(int counter) {
    if (counter < CH_HALF_AT) { palette_normal(); return; }
    if (!g_bp.charge_flash) return;
    int i = ((counter >> 3) & 0xFC) | ((counter >> 1) & 3);
    uint8_t c[3];
    read_normal();
    for (int k = 0; k < 3; k++) {
        c[k] = s_flash[k][i];
        if (c[k] == MM4_NORMAL[k]) c[k] = s_normal[k];      /* "unchanged" in MM4 is Mega Man 2's own colour here */
    }
    palette_set(c);
    C.flashing = 1;
}

/* ---- objects ---- */
static int full_alive(void) {
    for (int s = 2; s <= 4; s++)
        if (C.shot[s].kind == KIND_FULL && (RAM((uint16_t)(A_obj_flag + s)) & OBJ_EXISTS)) return 1;
    return 0;
}

static void fire(int kind) {
    if (!mm2_proto_shot_available()) { s_stat[ST_NOFIRE]++; return; }
    int slot = 0;
    for (int x = 4; x >= 2; x--)
        if (!(RAM((uint16_t)(A_obj_flag + x)) & OBJ_EXISTS)) { slot = x; break; }
    if (!slot || RAM(Z_out_of_screen) || full_alive()) { s_stat[ST_NOFIRE]++; return; }
    int muzzle_y=mm2_proto_muzzle_y(-1);
    if(mm2_proto_character() && (muzzle_y<0 || muzzle_y>=240)) { s_stat[ST_NOFIRE]++; return; }
    int right = (RAM(A_obj_flag) & OBJ_FACING_RIGHT) != 0;
    int dx = right ? 16 : -15;                 /* Mega Man 4: X+16 facing right, X-15 facing left */
    POKE((uint16_t)(A_obj_ptr + slot), 0x23);                                   /* a lemon's object */
    POKE((uint16_t)(A_obj_flag + slot), (uint8_t)((RAM(A_obj_flag) & OBJ_FACING_RIGHT) | 0x81));
    int xs = RAM(A_obj_x) + dx, scr = RAM(A_obj_screen) + (xs >> 8);           /* arithmetic shift: borrow */
    POKE((uint16_t)(A_obj_x + slot), (uint8_t)xs);
    POKE((uint16_t)(A_obj_screen + slot), (uint8_t)scr);
    POKE((uint16_t)(A_obj_xfrac + slot), 0);
    POKE((uint16_t)(A_obj_y + slot), (uint8_t)muzzle_y); /* MM4 Y-1, or the character's cannon */
    POKE((uint16_t)(A_yspd + slot), 0);
    POKE((uint16_t)(A_yspd_frac + slot), 0);
    POKE((uint16_t)(A_xspd + slot), 4);
    POKE((uint16_t)(A_xspd_frac + slot), 0x33);                                 /* $04.33 px/frame */
    POKE((uint16_t)(A_wcoll_index + slot), kind == KIND_FULL ? 3 : 1);
    POKE((uint16_t)(A_anim_hi + slot), 0);
    POKE((uint16_t)(A_anim_lo + slot), 0);
    POKE((uint16_t)(A_obj_temp + slot), 0);
    POKE((uint16_t)(A_obj_hp + slot), 0);
    Shot *sh = &C.shot[slot];
    memset(sh, 0, sizeof *sh);
    sh->kind = (uint8_t)kind;
    sh->dir = (uint8_t)right;
    sh->anim = kind == KIND_FULL ? 0x20 : 0x21;
    /* the shooting pose, as _use_weapons_lightly makes it */
    POKE(Z_timer, 0x0F);
    POKE(Z_hit_type, 1);
    s_stat[kind == KIND_FULL ? ST_FULL : ST_HALF]++;
    fire_sound(kind);
}

static void release(int c) {
    if (c >= CH_FULL_AT) fire(KIND_FULL);
    else if (c >= CH_HALF_AT) fire(KIND_HALF);
}

/* ---- hook sites ---- */

static void steer(void);
int mm2_charge_dispatch(void) {
    uint8_t st = RAM(Z_status), held = RAM(Z_joy_held), fresh = RAM(Z_joy_new);
    int slide = g_bp.slide && mm2_slide_active();
    if (RAM(Z_weapon) != 0 || st == 0) {                 /* only the Mega Buster charges; death / teleport clears */
        if (C.counter) s_stat[ST_CANCEL]++;
        C.counter = 0;
        C.pending = 0;
        if (RAM(Z_weapon) != 0) C.flashing = 0;          /* the game has repainted Mega Man for the new weapon */
        else palette_normal();
        s_last_counter = 0;
        steer();
        return 0;
    }
    int alive = st >= 3 && st <= 10;                     /* MM4 state < 4: ground, air, slide, ladder */
    if (alive) {
        if (C.counter && (held & BTN_B)) {
            C.counter++;
            if (C.counter >= CH_LOOP_AT) C.counter = CH_FULL_AT;     /* the loop $5C-$63 */
            palette_step(C.counter);
            charge_sound(C.counter);
        } else if (C.counter) {                           /* released */
            int c = C.counter;
            C.counter = 0;
            palette_normal();
            s_last_counter = 0;
            if (slide) C.pending = (uint8_t)c;            /* MM4's slide never calls the fire routine */
            else release(c);
        } else if ((fresh & BTN_B) && !slide) {           /* the press that fires a lemon starts the count */
            C.counter = 1;
        }
        if (C.pending && !slide) { release(C.pending); C.pending = 0; }
    }
    /* no new shot of any kind while a full shot flies (a press still starts a charge) */
    if (full_alive()) POKE(Z_joy_new, RAM(Z_joy_new) & (uint8_t)~BTN_B);
    steer();
    return 0;
}

/* the speed the shot's AI gives it for this frame, then its animation tick (Mega Man 4's draw pass) */
static void shot_ai(int slot, Shot *sh) {
    if (sh->kind == KIND_FULL && sh->anim == 0x20) {
        int y = sh->frame > 5 ? 5 : sh->frame;
        POKE((uint16_t)(A_xspd + slot), s_speed[y]);
        POKE((uint16_t)(A_xspd_frac + slot), 0);
        if (y == 5) { sh->anim = 0x23; sh->frame = sh->tick = 0; }
    }
    const AnimRec *ar = sh->anim == 0x20 ? &s_anim[0] : sh->anim == 0x23 ? &s_anim[1] : &s_anim[2];
    int t = sh->tick & 0x7F;
    sh->tick++;
    if (t == ar->dur) {
        sh->tick &= 0x80;
        if (sh->frame == ar->last) sh->frame = 0; else sh->frame++;
    }
}

/* Steer the charged shots once per frame, before the game moves them: from the dispatch (every loop that runs
 * Mega Man) or the after-run site, whichever comes first. */
static uint64_t s_steered_frames[MM2_COOP_SEATS] = {~0ull,~0ull,~0ull};
#define s_steered (s_steered_frames[mm2_coop_seat()])
static void steer(void) {
    if (s_steered == mm2_bp_frame()) return;
    s_steered = mm2_bp_frame();
    for (int s = 2; s <= 4; s++) {
        Shot *sh = &C.shot[s];
        if (!sh->kind) continue;
        if (!(RAM((uint16_t)(A_obj_flag + s)) & OBJ_EXISTS)) { memset(sh, 0, sizeof *sh); continue; }
        shot_ai(s, sh);
        if (sh->age < 255) sh->age++;
    }
    if (RAM(Z_status) == 0)                                /* teleporting: nothing of ours stays on screen */
        for (int s = 2; s <= 4; s++) memset(&C.shot[s], 0, sizeof C.shot[s]);
}
int mm2_charge_after_run(void) { steer(); return 0; }

static int sprite_for(const Shot *sh) {          /* index into s_spr (sid - 0x31) */
    const AnimRec *ar = sh->anim == 0x20 ? &s_anim[0] : sh->anim == 0x23 ? &s_anim[1] : &s_anim[2];
    return ar->spr[sh->frame] - SID_FIRST;
}

/* while drawing: the pool index (the real id is chosen at the frame's end) */
static int pool_index(uint8_t tile) {
    for (int i = 0; i < 6; i++) if (TILE_OF_SLOT[i] == tile) return i;
    return 0;
}

/* _object_common for a charged shot's slot: Mega Man 4's sprite replaces the lemon's */
int mm2_charge_object_begin(void) {
    int slot = RAM(Z_sprite_slot);
    if (slot < 2 || slot > 4 || !C.shot[slot].kind) return 0;
    const Shot *sh = &C.shot[slot];
    int z06 = RAM(0x06), right = sh->dir;
    const SprDef *sd = &s_spr[sprite_for(sh)];
    int y = RAM((uint16_t)(A_obj_y + slot));
    int cx = bp_rel_x((int)RAM((uint16_t)(A_obj_screen + slot)) << 8 | RAM((uint16_t)(A_obj_x + slot)));   /* camera-relative */
    int slot0 = z06 >> 2;
    CycModRegs r;
    cyc_mod_regs(&r);
    for (int i = 0; i < sd->n; i++) {
        int px = cx + sd->dx[right][i], py = y + sd->dy[right][i];
        int pi = pool_index(sd->tile[i]);
        int key = MM2_TK_CHARGE + pi;
        uint8_t wtile = (uint8_t)mm2_tp_id(key), wattr = (uint8_t)(sd->attr[i] ^ (right ? 0x40 : 0));
        if (px < 0 || px > 255) {
            if (py <= 0xEE && py >= 0) {
                int part = BP_WIDE_PART(px, py, wtile, wattr, -1, slot0);
                if (part >= 0) mm2_tp_note(key, -1, part);
            }
            continue;
        }
        if (z06 > 0xFC) { r.p |= 1; cyc_mod_set_regs(&r); return 1; }
        int part = -1;
        if (py > 0xEE || py < 0) py = 0xF8;
        else part = BP_WIDE_PART(px, py, wtile, wattr, z06 >> 2, z06 >> 2);
        mm2_tp_note(key, z06 >> 2, part);
        POKE((uint16_t)(A_oam + z06), (uint8_t)py);
        POKE((uint16_t)(A_oam + z06 + 1), wtile);
        POKE((uint16_t)(A_oam + z06 + 2), (uint8_t)(sd->attr[i] ^ (right ? 0x40 : 0)));
        POKE((uint16_t)(A_oam + z06 + 3), (uint8_t)px);
        z06 += 4;
    }
    POKE(0x06, (uint8_t)z06);
    r.p &= (uint8_t)~1;
    cyc_mod_set_regs(&r);
    return 1;
}

int mm2_charge_sprites_done(void) { return 0; }

int mm2_charge_extra(int slot, int rel) {
    if (slot < 2 || slot > 4 || !C.shot[slot].kind) return 0;
    const Shot *sh = &C.shot[slot];
    const SprDef *sd = &s_spr[sprite_for(sh)];
    int y = RAM((uint16_t)(A_obj_y + slot));
    for (int i = 0; i < sd->n; i++) {
        int py = y + sd->dy[sh->dir][i];
        if (py < 0 || py > 0xEE) continue;
        int key = MM2_TK_CHARGE + pool_index(sd->tile[i]);
        int part = mm2_sprites_character_extra(rel + sd->dx[sh->dir][i], py, mm2_tp_id(key),
            sd->attr[i] ^ (sh->dir ? 0x40 : 0), slot);
        if (part >= 0) mm2_tp_note(key, -1, part);
    }
    return 1;
}

/* ---- damage ----
 * Mega Man 4: lemon 1, half 1, full 3 x the target's buster damage; a full shot goes on only through what it
 * kills (target HP < 3d) and is destroyed otherwise.  Mega Man 2's buster routines (enemy: $E652, boss: $A601)
 * load the damage into $00, destroy the shot with LSR flag,X, then subtract: three sites each. */
static int s_rec_hp, s_rec_dmg;
static void hit_decide(void);
static int cur_slot(void) { CycModRegs r; cyc_mod_regs(&r); return r.x; }
static int full_slot(int s) { return s >= 2 && s <= 4 && C.shot[s].kind == KIND_FULL && RAM(Z_weapon) == 0; }

int mm2_charge_hit_scale(void) {           /* $00 = the buster's damage vs this target (before the difficulty) */
    if (!full_slot(cur_slot())) return 0;
    int d = RAM(0x00) * 3;
    POKE(0x00, (uint8_t)(d > 255 ? 255 : d));
    return 0;
}

static int hit_record(int hp_addr, int decide_now) {      /* the game is about to destroy the shot */
    int s = cur_slot();
    C.keep_valid = 0;
    if (!full_slot(s)) return 0;
    C.keep_valid = 1;
    C.keep_slot = (uint8_t)s;
    C.keep_flag = RAM((uint16_t)(A_obj_flag + s));
    C.keep_hp = (uint16_t)hp_addr;
    if (decide_now) hit_decide();
    return 0;
}
/* Mega Man 4: the shot goes on exactly when the hit kills (target HP < the final damage in $00) */
static void hit_decide(void) {
    if (!C.keep_valid) return;
    s_rec_hp = RAM(C.keep_hp);
    s_rec_dmg = RAM(0x00);
    if (RAM(C.keep_hp) < RAM(0x00)) {
        POKE((uint16_t)(A_obj_flag + C.keep_slot), C.keep_flag);
        s_stat[ST_PASS]++;
    } else s_stat[ST_DESTROYED]++;
    C.keep_valid = 0;
}
int mm2_charge_hit_record_enemy(void) { return hit_record(A_obj_hp + RAM(Z_sprite_slot), 0); }
int mm2_charge_hit_record_boss(void) { return hit_record(A_obj_hp + 1, 0); }
/* enemy: after the LSR (difficulty already applied, $00 final); boss: after JSR calc_difficulty */
int mm2_charge_hit_restore(void) { hit_decide(); return 0; }

/* ---- host glue ---- */
void mm2_charge_register(void) {}

void mm2_charge_configure(int enabled) {
    if (enabled && !load_data()) {
        fprintf(stderr, "[Mods] charge: the Mega Man 4 image does not hold the expected charge data\n");
        enabled = 0;
    }
    if (!enabled && s_on) {
        mm2_tp_release_range(MM2_TK_CHARGE, MM2_TK_CHARGE_N);
        palette_normal();
    }
    if (enabled) {
        g_bp.charge_sound = g_bp.charge_flash = 1;
        mm2_audio_reset();
    }
    s_on = enabled;
    g_bp.charge = enabled;
}

void mm2_charge_reset(void) {
    for (int i = 0; i < MM2_COOP_SEATS; i++) s_steered_frames[i] = ~0ull;
    memset(s_players, 0, sizeof s_players);
    memset(s_stat, 0, sizeof s_stat);
    for (int i = 0; i < MM2_COOP_SEATS; i++) s_last_counters[i] = 0;
}
void mm2_charge_reset_seat(int seat) {
    if(seat<0 || seat>=MM2_COOP_SEATS)return;
    memset(&s_players[seat],0,sizeof s_players[seat]);
    s_last_counters[seat]=0;s_steered_frames[seat]=~0ull;
}

void mm2_charge_cancel(void) {
    for (int i = 2; i <= 4; i++) if (C.shot[i].kind)
        POKE((uint16_t)(A_obj_flag + i), 0);
    palette_normal();
    memset(&C, 0, sizeof C);
    s_last_counter = 0;
    mm2_audio_reset();
}

void mm2_charge_frame_end(void) {}     /* the tiles are the allocator's (mm2_tp_frame_end) */

int mm2_charge_state_get(uint8_t *buf, int cap) {
    if ((size_t)cap < sizeof s_players) return -1;
    memcpy(buf, s_players, sizeof s_players);
    return (int)sizeof s_players;
}
int mm2_charge_state_set(const uint8_t *buf, int len) {
    if (len != (int)sizeof s_players) return 0;
    for (int i = 0; i < MM2_COOP_SEATS; i++) s_steered_frames[i] = ~0ull;
    memcpy(s_players, buf, sizeof s_players);
    return 1;
}
/* A BP01 record (the charge as before the tile allocator): its borrowed tiles are adopted by the allocator, the counter and shots carry on. */
int mm2_charge_state_set_v1(const uint8_t *buf, int len) {
    typedef struct { int16_t part; int8_t slot; uint8_t idx; } ShotEntV1;
    typedef struct {
        uint8_t counter, flashing, pending, shot_drawn, tiles_in, bk_valid, nents, cur[6], pool[6];
        uint64_t mine;
        ShotEntV1 ents[48];
        uint8_t last_need, keep_slot, keep_flag, keep_valid;
        uint16_t keep_hp;
        Shot shot[5];
        uint8_t backup[6][16];
    } ChargeV1;
    if (len != (int)sizeof(ChargeV1)) return 0;
    ChargeV1 o;
    memcpy(&o, buf, sizeof o);
    memset(&C, 0, sizeof C);
    C.counter = o.counter; C.flashing = o.flashing; C.pending = o.pending;
    C.keep_slot = o.keep_slot; C.keep_flag = o.keep_flag; C.keep_valid = o.keep_valid; C.keep_hp = o.keep_hp;
    memcpy(C.shot, o.shot, sizeof C.shot);
    if (o.tiles_in && o.bk_valid && s_on)
        for (int i = 0; i < 6; i++) mm2_tp_adopt_v1(MM2_TK_CHARGE + i, o.pool[i], o.backup[i]);
    s_steered = ~0ull;
    return 1;
}

int mm2_charge_json(char *buf, int cap) {
    return snprintf(buf, (size_t)cap,
                    "\"charge\":{\"on\":%d,\"counter\":%d,\"flash\":%d,\"half\":%llu,\"full\":%llu,\"pass\":%llu,\"destroyed\":%llu,\"rec\":[%d,%d],\"shots\":[%d,%d,%d],\"s4\":[%d,%d,%d,%d],\"clash\":%llu,\"tin\":%d,\"pool\":\"%02X%02X%02X%02X%02X%02X\",\"lastneed\":%d}",
                    s_on, C.counter, C.flashing, (unsigned long long)s_stat[ST_HALF], (unsigned long long)s_stat[ST_FULL],
                    (unsigned long long)s_stat[ST_PASS], (unsigned long long)s_stat[ST_DESTROYED], s_rec_hp, s_rec_dmg, C.shot[2].kind, C.shot[3].kind, C.shot[4].kind, C.shot[4].anim, C.shot[4].frame, C.shot[4].tick, C.shot[4].age, (unsigned long long)mm2_tp_clashes(), 0, mm2_tp_id(MM2_TK_CHARGE), mm2_tp_id(MM2_TK_CHARGE + 1), mm2_tp_id(MM2_TK_CHARGE + 2), mm2_tp_id(MM2_TK_CHARGE + 3), mm2_tp_id(MM2_TK_CHARGE + 4), mm2_tp_id(MM2_TK_CHARGE + 5), 0);
}
