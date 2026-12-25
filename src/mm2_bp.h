/*
 * mm2_bp.h - Mega Man 2 (USA) Mega Man 4 backports (slide, charged buster).
 *
 * Opt-in mods on the cycle backend.  Everything the mods change is done
 * through hook sites (game.toml [[mod_function_hook]], runner/cyc/cyc_hooks.h)
 * on the game's own routines, RAM pokes at those sites, CHR-RAM uploads
 * (cyc_mod_chr_poke) and an audio overlay (CycHostExtras.audio_mix); stock
 * behaviour is untouched while a feature is off (its hooks are disabled).
 * Donor data (graphics, constants, sound scripts) is read at start from the
 * Mega Man 4 (USA) image the player supplies; nothing from it is stored in
 * this repository.  See docs/BACKPORTS.md.
 *
 * Addresses are those of the lsmmega/mm2 disassembly: the fixed bank
 * ($C000-$FFFF) and bank $0E ($8000-$BFFF, switched in for all of gameplay).
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
void mm2_tp_native_poke(uint16_t offset, uint8_t value);
uint8_t mm2_tp_native_byte(uint16_t offset);

#include "cyc_core.h"
#include "cyc_mod.h"

/* ---- MM2 RAM (ram/ram.asm) ---- */
enum {
    Z_scroll_x        = 0x1F,   /* zscreen_xcoord */
    Z_screen_id       = 0x20,
    Z_joy_held        = 0x23,   /* zjoy1_pressed: buttons held */
    Z_joy_edge        = 0x25,   /* zjoy1_pressed_frame */
    Z_joy_new         = 0x27,   /* zjoy1_pressed_bits: newly pressed this frame */
    Z_stage           = 0x2A,
    Z_sprite_slot     = 0x2B,   /* zsprites_pointer: the object being drawn */
    Z_status          = 0x2C,   /* zmegaman_status */
    Z_ladder          = 0x35,   /* zladder_flag */
    Z_timer           = 0x36,
    Z_scroll_dir      = 0x37,
    Z_hit_type        = 0x3D,   /* zmegaman_hit_type: 0 or the shooting variant */
    Z_slip_frac       = 0x3E,
    Z_slip            = 0x3F,
    Z_slip_wind       = 0x40,   /* ice ($80), conveyor/wind flags */
    Z_toward          = 0x42,
    Z_pal_timer       = 0x44,
    Z_invincible      = 0x4B,
    Z_wind_toward     = 0xAF,
    Z_weapon          = 0xA9,   /* zcurrent_weapon (0 = buster) */
    Z_time_stopper    = 0xAA,
    Z_boss_ai         = 0xB1,
    Z_out_of_screen   = 0xF9,
    Z_water           = 0xFB,
    A_oam             = 0x0200,
    A_palette         = 0x0356,   /* acurrent_background_palette: 32 bytes, sprite palettes at +$10 */
    A_obj_ptr         = 0x0400,
    A_obj_flag        = 0x0420,
    A_obj_screen      = 0x0440,
    A_obj_x           = 0x0460,
    A_obj_xfrac       = 0x0480,
    A_obj_y           = 0x04A0,
    A_obj_yfrac       = 0x04C0,
    A_obj_temp        = 0x04E0,
    A_wcoll_index     = 0x0590,   /* aweapon_collision_index */
    A_xspd            = 0x0600,
    A_xspd_frac       = 0x0620,
    A_yspd            = 0x0640,
    A_yspd_frac       = 0x0660,
    A_anim_lo         = 0x0680,
    A_anim_hi         = 0x06A0,
    A_obj_hp          = 0x06C0,
    A_coll_x          = 0x06E0,
};
enum {   /* constants/button.asm, constants/flags.asm */
    BTN_A = 0x01, BTN_B = 0x02, BTN_SELECT = 0x04, BTN_START = 0x08,
    BTN_UP = 0x10, BTN_DOWN = 0x20, BTN_LEFT = 0x40, BTN_RIGHT = 0x80,
    OBJ_FACING_RIGHT = 0x40, OBJ_EXISTS = 0x80,
};

/* The machine's CPU RAM (reads; writes go through cyc_mod_poke). */
extern const uint8_t *mm2_bp_ram;
#ifndef MM2_RAM_ACCESS_DEFINED
#define MM2_RAM_ACCESS_DEFINED
static inline uint8_t RAM(uint16_t a) { return mm2_bp_ram[a & 0x7FF]; }
static inline void    POKE(uint16_t a, uint8_t v) { cyc_mod_poke(a, v); }
#endif

/* The widescreen mod (when built in) draws sprites from its own list; parts this mod writes to OAM are reported to it
 * with their true camera-relative X (mm2_ws.h mm2_sprites_add_native) so they render in the margins. */
#ifdef MM2_HAS_WIDESCREEN
int  mm2_sprites_add_native(int rel, int y, int tile, int attr, int oam_slot, int key);
void mm2_sprites_set_object(int slot);
void mm2_sprites_set_part_tile(int part, int tile);
int  mm2_sprites_part_count(void);
int  mm2_sprites_part_tile(int part);
#define BP_WIDE_PART(rel, y, tile, attr, slot, key) mm2_sprites_add_native(rel, y, tile, attr, slot, key)
#define BP_PAGE_PARTS() mm2_sprites_part_count()
#define BP_PAGE_PART_TILE(i) mm2_sprites_part_tile(i)
#define BP_SET_OBJECT(slot) mm2_sprites_set_object(slot)
#define BP_SET_PART_TILE(part, tile) mm2_sprites_set_part_tile(part, tile)
#else
#define BP_WIDE_PART(rel, y, tile, attr, slot, key) (-1)
#define BP_PAGE_PARTS() 0
#define BP_PAGE_PART_TILE(i) (-1)
#define BP_SET_OBJECT(slot) ((void)0)
#define BP_SET_PART_TILE(part, tile) ((void)0)
#endif
#define BP_OBJECT_DUST 0x1F      /* parts drawn after the last object (the slide's dust) belong to no object */
/* X of a world position (screen * 256 + x) relative to the camera (screen id * 256 + scroll x) */
static inline int bp_rel_x(int world16) { return world16 - ((int)RAM(Z_screen_id) << 8 | (int)RAM(Z_scroll_x)); }

/* ---- features and options (mm2_bp_core.c) ---- */
typedef struct {
    int      slide, charge;           /* the feature is on */
    /* slide */
    int      slide_dust;              /* 0/1 */
    int      slide_sound;
    /* charge */
    int      charge_sound;
    int      charge_flash;
    int      charge_damage_mm4;       /* 1 = MM4 damage ratios, 0 = ... */
} Mm2BpConfig;
extern Mm2BpConfig g_bp;
extern int g_bp_log;
extern int g_bp_audio_mute;          /* take the channels an effect owns (mute MM2's music on them) */
extern int g_bp_audio_enabled;       /* play MM4's sound effects (the donor driver) */                  /* verbose per-frame log requested */

void mm2_bp_set_feature(int which, int enabled);   /* 0 slide, 1 charge */
void mm2_bp_reset_features(void);
int mm2_bp_player_feature(int which);
void mm2_bp_register(void);
int  mm2_bp_pass_done(void);          /* the sprite pass finished this frame (no: a lag frame, the OAM page is the last one again) */
int  mm2_bp_tiles_pending(void);   /* CHR RAM tiles will change at this frame's frame_end */
void mm2_bp_refresh_hooks(void);              /* enable exactly the hook sites the on features need */
const struct CycHostExtras *mm2_bp_extras(void);

/* ---- the donor image (mm2_bp_donor.c) ---- */
enum { MM4_PAYLOAD_SIZE = 0x80000 };
typedef struct {
    const uint8_t *prg;               /* 512 KiB payload (no iNES header); NULL until loaded */
} Mm4Donor;
extern Mm4Donor g_mm4;
/* Read and verify the player's Mega Man 4 (USA) image.  False (and *why) when
 * the file is missing, the wrong size or not the supported revision. */
bool mm4_donor_load(const char *path, char *why, size_t why_size);
void mm4_donor_unload(void);
/* file offset of an MMC3 PRG bank:address (bank 8 KiB, address 8000-FFFF mod 2000) */
static inline uint32_t mm4_off(unsigned bank, unsigned addr) { return bank * 0x2000u + (addr & 0x1FFFu); }
static inline uint8_t mm4_byte(unsigned bank, unsigned addr) { return g_mm4.prg[mm4_off(bank, addr)]; }

/* ---- shared services ---- */
void mm2_bp_logf(const char *fmt, ...);
uint64_t mm2_bp_frame(void);          /* frames run since power on */
bool mm2_bp_chr_upload(uint16_t ppu_addr, const uint8_t *tile16);   /* one 8x8 tile into CHR RAM */

/* terrain class at world (x16, y) as the game computes it; call inside an isolated scope (mm2_bp_core.c) */
int mm2_bp_probe_class(int x16, int y);
int mm2_bp_scan_stage(const char *path);     /* dev: every tile class of the stage into a file */

/* ---- the CHR tile allocator (mm2_bp_tiles.c) ----
 * Every backport graphic is drawn with a placeholder tile id and noted by key; at the frame's end, when the OAM page is
 * final, each key gets an id no other sprite of the page (OAM or widescreen list) uses and CHR RAM is changed to match. */
enum {
    MM2_TK_CHARGE = 0,  MM2_TK_CHARGE_N = 6,        /* the charged shot's 6 tiles */
    MM2_TK_SLIDE = 6,   MM2_TK_SLIDE_N = 11,        /* the slide pose, part order */
    MM2_TK_DUST = 17,   MM2_TK_DUST_N = 3,
    MM2_TK_HURT = 20,   MM2_TK_HURT_N = 15,         /* the hurt-in-slide poses' distinct tiles */
    MM2_TK_CHARACTER = 40,                          /* Proto Man's tiles, up to key 1023 */
    /* 1024+key: seat 1's backport tiles; 1088+seat*16: each seat's weapon
     * tiles; 1152+key: seat 2's backport tiles. */
    MM2_TK_BASS = 1200,                             /* Bass's tiles, up to the last key */
    MM2_TP_KEYS = 2048, /* character tiles plus seat-qualified dynamic effects */
};
void mm2_tp_define(int key, const uint8_t *pix16);
void mm2_tp_define_shared(int key,const uint8_t *pix16);
int  mm2_tp_id(int key);                             /* placeholder to draw with now */
void mm2_tp_note(int key, int oam_slot, int part);   /* an entry drawn with it (oam_slot / part -1 when none) */
void mm2_tp_frame_end(void);
int  mm2_tp_pending(void);                           /* CHR RAM will change at this frame's end */
void mm2_tp_release_range(int first, int count);
void mm2_tp_reset(void);
void mm2_tp_adopt_v1(int key, int id, const uint8_t *backup);   /* a BP01 record's borrowed tile */
uint64_t mm2_tp_clashes(void);
int  mm2_tp_state_get(uint8_t *buf, int cap);
int  mm2_tp_state_set(const uint8_t *buf, int len);
int  mm2_tp_json(char *buf, int cap);

/* ---- slide (mm2_bp_slide.c) ---- */
int  mm2_slide_active(void);
void mm2_slide_select_context(void);
int  mm2_slide_dispatch(void);        /* hook callbacks (return nonzero = handled) */
int  mm2_slide_after_run(void);
int  mm2_slide_object_begin(void);
int  mm2_slide_extra(int rel);
void mm2_slide_dust_extra(void);
int  mm2_slide_sprites_done(void);
int  mm2_slide_contact(void);
void mm2_slide_configure(int enabled);
void mm2_slide_reset(void);
void mm2_slide_reset_seat(int seat);
void mm2_slide_frame_end(void);
int  mm2_slide_state_get(uint8_t *buf, int cap);
int  mm2_slide_state_set(const uint8_t *buf, int len);
int  mm2_slide_state_set_v1(const uint8_t *buf, int len);   /* a BP01 record (fixed-slot tiles) */
int  mm2_slide_json(char *buf, int cap);

/* ---- charge (mm2_bp_charge.c) ---- */
void mm2_charge_register(void);
int  mm2_charge_dispatch(void);
int  mm2_charge_after_run(void);
int  mm2_charge_object_begin(void);
int  mm2_charge_sprites_done(void);
int  mm2_charge_hit_scale(void);            /* damage sites: scale, record (enemy/boss), restore */
int  mm2_charge_hit_record_enemy(void);
int  mm2_charge_hit_record_boss(void);
int  mm2_charge_hit_restore(void);
void mm2_charge_configure(int enabled);
void mm2_charge_reset(void);
void mm2_charge_reset_seat(int seat);
void mm2_charge_frame_end(void);
int  mm2_charge_state_get(uint8_t *buf, int cap);
int  mm2_charge_state_set(const uint8_t *buf, int len);
int  mm2_charge_state_set_v1(const uint8_t *buf, int len);
int  mm2_charge_json(char *buf, int cap);

/* ---- audio overlay (mm2_bp_audio.c): MM4's sound effects, synthesised ---- */
void mm2_audio_reset(void);
void mm2_audio_play(int sfx);
void mm2_audio_frame_end(void);       /* requests made this frame reach the driver now (MM4's NMI-drained queue) */
void mm2_audio_stop(int sfx);
void mm2_audio_mix(int16_t *samples, size_t count);
