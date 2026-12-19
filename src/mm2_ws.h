/*
 * mm2_ws.h - Mega Man 2 (USA) adaptive widescreen, shared parts.
 *
 * Opt-in mod on the cycle backend: hook sites (game.toml, runner/cyc/
 * cyc_hooks.h) observe the game's own sprite and spawn routines, a compositor
 * (runner/cyc/cyc_render.h) paints the wide picture at cyc_video's width, and
 * the game's own logic is only changed through those hooks while the mod is
 * on.  See docs/WIDESCREEN.md.  Addresses are those of the lsmmega/mm2
 * disassembly (fixed bank $C000-$FFFF, bank $0E at $8000-$BFFF), which assemble
 * to the retail bytes for those banks.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "cyc_core.h"
#include "cyc_mod.h"

/* ---- RAM ---- */
enum {
    RAM_zstart_scrolling_mapset = 0x14,  /* first screen of the current horizontal run */
    RAM_zend_scrolling_mapset   = 0x15,  /* last screen of the run */
    RAM_zscreen_update_flag     = 0x1B,
    RAM_znmi_wait               = 0x1D,
    RAM_zscreen_xcoord          = 0x1F,  /* camera X within its screen */
    RAM_zscreen_id              = 0x20,  /* camera screen: world X = id * 256 + xcoord */
    RAM_zscreen_ycoord          = 0x22,
    RAM_zcurrent_stage          = 0x2A,  /* 0-7 the robot masters, 8-13 Wily 1-6 */
    RAM_zsprites_pointer        = 0x2B,
    RAM_zscroll_direction       = 0x37,  /* nonzero while a screen transition runs (bit 0: vertical) */
    RAM_ztoward                 = 0x42,  /* $40: the last movement was rightward */
    RAM_zleft_enemies_index     = 0x48,
    RAM_zright_enemies_index    = 0x49,
    RAM_zleft_items_index       = 0x4C,
    RAM_zright_items_index      = 0x4D,
    RAM_zboss_ai_pointer        = 0xB1,
    RAM_zcurrent_boss           = 0xB3,
    RAM_zmecha_dragon_xcoord    = 0xB8,
    RAM_zmecha_dragon_screen    = 0xB9,
    RAM_aobject_pointer         = 0x0400,
    RAM_aobject_flag            = 0x0420,
    RAM_aobject_screen          = 0x0440,
    RAM_aobject_xcoord          = 0x0460,
    RAM_aobject_ycoord          = 0x04A0,
    RAM_OAM                     = 0x0200,
};

/* The machine's CPU RAM (reads; writes go through cyc_mod_poke). */
extern const uint8_t *mm2_ram;
#ifndef MM2_RAM_ACCESS_DEFINED
#define MM2_RAM_ACCESS_DEFINED
static inline uint8_t RAM(uint16_t a) { return mm2_ram[a & 0x7FF]; }
static inline void    POKE(uint16_t a, uint8_t v) { cyc_mod_poke(a, v); }
#endif
static inline int     camera16(void) { return RAM(RAM_zscreen_id) << 8 | RAM(RAM_zscreen_xcoord); }
/* These two Metal Man Springer placements sit inside the shutter approach floor. */
static inline bool mm2_game_skip_enemy(int stage, int index) {
    return stage == 6 && (index == 20 || index == 21);
}
/* Alien's stars use screen-local X; its lab replaces the stage nametables
 * and increments the camera page without moving those objects. */
static inline int mm2_native_arena(void) {
    return RAM(RAM_zcurrent_stage) == 13 && RAM(RAM_zcurrent_boss) == 13 && RAM(RAM_zboss_ai_pointer) != 0;
}

/* ---- configuration (mm2_ws.c) ---- */
typedef enum { MM2_SPAWN_WIDENED = 0, MM2_SPAWN_CLASSIC } Mm2SpawnMode;
extern int          g_mm2_enabled;
extern int          g_mm2_hud_edges;
extern int          g_mm2_pipi_entry;
extern int          g_mm2_flicker_free;   /* No sprite flicker: draw every part of the frame, in a fixed priority (mm2_ws_sprites.c), not the
                                             game's 64-slot page and the PPU's eight sprites a line.  A feature of its own (docs/SPRITE_FLICKER.md):
                                             the widescreen draws its sprites the same way when it is on. */
void mm2_noflicker_set(int enabled);   /* the feature's switch (mods/noflicker_plugin.c, --no-flicker) */
int  mm2_ws_composing(void);           /* the compositor is on: the widescreen or No sprite flicker */
void mm2_ws_set_mod_enabled(int enabled);
void mm2_ws_configure(const char *aspect, const char *spawns, const char *hud);
extern Mm2SpawnMode g_mm2_spawns;

/* ---- stage data and the visible window (mm2_ws_world.c) ---- */
/* The cartridge's PRG, copied once (no game bytes are ever stored in the
 * repository; the image the player supplies is read at start). */
bool mm2_world_init(void);
bool mm2_world_ready(void);
/* The remembered native picture (see mm2_ws_world.c): sync from the window, read with the shadow. */
void mm2_world_reset(void);
void mm2_world_invalidate_presentation(void);
void mm2_world_register_state(void);
uint64_t mm2_world_generation(void);
void mm2_world_sync(int stage, int cam);
bool mm2_world_shadow_tile(int stage, int wx, int wy, uint8_t *tile, uint8_t *palette);
/* The 8x8 background tile and its palette (0-3) at world pixel (wx, wy) of
 * the stage's map, as the game's own streaming draws it. wy 0-255. */
bool mm2_world_tile(int stage, int wx, int wy, uint8_t *tile, uint8_t *palette);
/* The same by screen and the column within it (0-255). */
bool mm2_world_tile_screen(int stage, int screen, int x, int wy, uint8_t *tile, uint8_t *palette);
/* A vertical transition from the run [cur_start, cur_end] at scroll_index in direction
 * dir (1 up, 3 down), as _check_scroll chooses it: the run scrolled into (read from the
 * stage's scroll table at $B400 of its bank) and its first screen.  False when the
 * table has none. */
/* The screens a run is joined to by door links (an entry's $20 flag means a door to the next
 * run): [left, right] screens of the chain, with the world on both sides of a door real. */
void mm2_world_component(int stage, int scroll_index, int cur_start, int cur_end, int *left, int *right);
/* A byte of the stage's bank at the CPU address it has when switched in ($8000-$BFFF). */
uint8_t mm2_world_bank_byte(int stage, uint16_t addr);
/* A byte of any PRG bank (0-15) at its switched-in address. */
uint8_t mm2_world_prg_byte(int bank, uint16_t addr);
bool mm2_world_vertical_arrived(int stage, int scroll_index, int dir, int cam_screen, int cur_start, int cur_end,
                                int *start, int *end);
bool mm2_world_vertical_target(int stage, int scroll_index, int dir, int cam_screen, int cur_start, int cur_end,
                               int *start, int *end, int *screen);
/* The map's extent for the horizontal run [start, end] (screens): world X
 * [start * 256, end * 256 + 256). */
static inline int mm2_run_left(int start) { return start * 256; }
static inline int mm2_run_right(int end) { return end * 256 + 256; }
/* World X at canvas column 0 for a canvas of `width` and the camera `cam`
 * inside the run [left, right): the native picture stays in the canvas, the
 * run's edges anchor the view, a run narrower than the canvas is centered.
 * Returns the canvas column of native column 0 through *native_x0. */
int mm2_view_left(int cam, int width, int run_left, int run_right, int *native_x0);

/* ---- the wide sprite list (mm2_ws_sprites.c) ---- */
/* Another mod that writes OAM parts itself (the Mega Man 4 backports: slide/hurt pose, dust, charged shots) reports
 * each part here, with its true X relative to the camera (world X - camera X, unclamped) and the OAM slot it took
 * (-1 when the part is outside the native 256 columns and was not written), so the wide compositor draws it like a
 * part the game's own _object_common produced.  `key` orders it among the others (the OAM slot). */
int  mm2_sprites_add_native(int rel, int y, int tile, int attr, int oam_slot, int key);   /* returns the part index, -1 none */
void mm2_sprites_set_part_tile(int part, int tile);   /* retile a part added this frame (its CHR slot is chosen at the end of the frame) */
/* The object slot the parts added with mm2_sprites_add_native are attributed to (-1: the object being drawn, $2B). */
void mm2_sprites_set_object(int slot);
enum { MM2_MAX_PARTS = 256 };
typedef struct {
    /* Host presentation identity; stripped from every serialized frame/page.
     * Position interpolation follows the actor root, not changing tile slots. */
    uint64_t source;
    int32_t root_x;
    int16_t root_y;
    int16_t  rel;     /* canvas-relative X of the part: world X - camera X (the native picture's own columns) */
    uint8_t  y, tile, attr;
    uint8_t  key;     /* OAM slot it took or would take: the draw priority (lower on top) */
    uint8_t  flags;   /* MM2_PART_* */
    uint8_t  slot;    /* the OAM slot the game wrote it to (latched with the page), 0xFF: none (hidden, or drawn by the host) */
    uint16_t character_key; /* immutable character art; independent of borrowed CHR slots */
    uint8_t  seat;    /* co-op seat whose palette colors the part (0 outside co-op) */
    uint8_t  spare[5]; /* explicit padding: serialized frames carry no indeterminate bytes */
} Mm2Part;
enum {
    MM2_PART_EMITTED = 1,  /* the game wrote it to OAM at its true position */
    MM2_PART_HUD     = 2,  /* a health or energy bar sprite */
    MM2_PART_FOREIGN = 4,  /* an OAM slot no object routine wrote (READY text and the like) */
    MM2_PART_CHARACTER = 8, /* external character palette; pixels use allocated CHR tiles */
    MM2_PART_CHARACTER_EFFECT = 16, /* native/donor effect pixels, character tint */
    MM2_PART_PORTRAIT = 64, /* Proto Man portrait or weapon capsule colors */
    MM2_PART_PICKUP = 128,  /* weapon capsule uses the defeating player's palette */
};
typedef struct {
    uint32_t version;
    uint8_t  valid;            /* a DMA of a gameplay frame has been latched */
    uint8_t  gameplay;         /* the frame was drawn by _sprites */
    uint8_t  stage, scroll_direction;
    int32_t  cam;              /* camera world X the picture was drawn with */
    uint8_t  run_start, run_end;
    uint8_t  next_start, next_end;   /* during a vertical transition: the run being scrolled into */
    uint8_t  scroll_index, next_screen;  /* the screen scrolled into */
    uint8_t  comp_left, comp_right;      /* the screens joined to the run by doors (the whole room chain) */
    uint8_t  next_comp_left, next_comp_right, stage_on, z00_restore;  /* z00_restore/z00: the part hook has changed $00 and must restore it */
    uint8_t  z00, native_arena, native_background, pad5;
     /* stage_on: the game was in a stage scene (see mm2_ws_sprites.c) */
    uint8_t  oam[256];
    uint16_t count;
    uint16_t phantoms;         /* parts the game wrote at a wrapped position (removed from its OAM) */
    Mm2Part  parts[MM2_MAX_PARTS];
} Mm2Frame;
extern Mm2Frame g_mm2_frame;   /* the latched frame the compositor draws */
int mm2_interpolation_background(int view,int canvas_x,int width,int camera,int painter,
    const uint32_t *pixels,const uint8_t *opaque,const uint32_t *palette);
void mm2_interpolation_part(int view,const Mm2Part *part,int x,const uint32_t pixels[64]);
void mm2_sprites_configure(int enabled);   /* the sprite list: on for the widescreen or No sprite flicker */
int  mm2_sprites_page_cut(void);           /* the latest page stopped at the 64th OAM slot (the game's own cut) */
void mm2_sprites_reset(void);
uint64_t mm2_sprites_stat(int which);
void mm2_sprites_pose(int *emit, int *total, int *mism);   /* Mega Man parts written / listed, OAM slots differing from their part */

int mm2_sprites_world_extra(int rel, int y, int tile, int attr);

/* ---- 4:3-spawns previews (mm2_ws_preview.c) ----
 * With "4:3 spawns" the game's simulation is untouched (the hooks that change it are off).  The objects the
 * original window has not created yet are drawn from the stage's spawn tables, host side: the game's own
 * `_generate_*` and `_draw_enemies_with_animation` run in an isolated call (cyc_mod_isolate_begin: a machine
 * whose cycles clock nothing, restored afterwards), so a preview costs the guest nothing and is the game's own
 * first frame of that object.  It disappears in the frame the real object is created. */
enum { MM2_MAX_PREVIEW_PARTS = 192 };
typedef struct {
    int      cam;                       /* camera world X the parts' `rel` is relative to */
    int      count;
    Mm2Part  parts[MM2_MAX_PREVIEW_PARTS];
} Mm2Previews;
extern Mm2Previews g_mm2_previews;
void mm2_preview_update(void);           /* frame begin: rebuild the list (empty unless classic spawns in a stage) */
void mm2_preview_clear(void);
uint64_t mm2_preview_stat(int which);    /* 0 isolated scopes, 1 entries drawn, 2 failures */

/* ---- the game's logic under the mod (mm2_ws_game.c) ---- */
void mm2_game_configure(int enabled);
void mm2_game_reset(void);
void mm2_game_frame_end(void);
void mm2_game_actor_abort(void);
/* The live view window in world X: [left, left + width) for the current frame. */
void mm2_game_view(int *left, int *right);
bool mm2_generator_bounds(int stage, int type, int index, int *left, int *right);
int mm2_pipi_entry_offset(int slot, int cam);
extern int g_mm2_view_width;   /* the SIMULATION width: spawning, culling and the object frames use it.  It is the
                                  widest window seen since the stage start or respawn and never shrinks inside a room, so
                                  resizing the window cannot despawn what a wider view already created. */
void mm2_game_frame_begin(int window_width);
/* Whether the game is in a stage (hook sites at the scene entries; saved with the game record):
 * MM2_SCENE_STAGE, MM2_SCENE_MENU (the pause menu over a stage: the picture stays wide, the stage frozen) or 0. */
enum { MM2_SCENE_OFF = 0, MM2_SCENE_STAGE = 1, MM2_SCENE_MENU = 2 };
int  mm2_scene_get(void);
void mm2_scene_set(int on);
uint64_t mm2_game_stat(int which);
int  mm2_game_json(char *buf, int cap);
