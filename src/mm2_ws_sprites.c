/* mm2_ws_sprites.c - the wide sprite list.
 *
 * The game's object drawing (home/sprites.asm _object_common) computes each
 * sprite part's X as 8 bits: (object X - camera X) + the part's offset, and
 * hides a part whose sum carries.  An object beyond the native screen would
 * wrap to the opposite side, and one only partly inside loses its outside
 * parts.  The hook sites record every part of every object with its true
 * world-relative X from the object's 16-bit position; at the OAM DMA the list
 * is latched with the OAM page and the camera.  The compositor draws from
 * that list (plus the slots no object wrote: the health bars, READY).  A part
 * the game would have written at a wrapped position is hidden in its OAM
 * (without using a slot) so the 64-slot budget is not spent on phantoms. */
#include "mm2_ws.h"
#include "mm2_proto.h"
#include "mm2_coop.h"
#include "mm2_coop_overflow.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_function_hooks.h"
#include "mod_savestate.h"

Mm2Frame g_mm2_frame;
static int s_scene_stage;      /* MM2_SCENE_*: 0 not a stage, 1 a stage, 2 the pause menu over a stage */

typedef struct {
    Mm2Part parts[MM2_MAX_PARTS];
    int     count;
    int     owner[64];        /* OAM slot -> part index, -1 none */
    uint8_t objslot[MM2_MAX_PARTS];   /* the object (slot $2B) that drew the part */
    int     hud_start[4], hud_count;
    int     cam;              /* world X of the camera this page was drawn with */
    int     object_rel;       /* current object's world X - camera X */
    int     cur;              /* current part index, -1 none */
    uint8_t z00;
    int     z00_restore;
} PageState;
static PageState s_b;
static struct {unsigned frame,generation;int kind,x,y;} s_sources[MM2_COOP_SEATS][256];
static unsigned s_source_frame;
static void source_part(Mm2Part *p,int object) {
    int physical=object<32?object:(RAM(RAM_zsprites_pointer)&31);
    int owner=physical<16?mm2_coop_seat():0;
    if(object<0 || object>=256){p->source=0;p->root_x=p->root_y=0;return;}
    int x=(RAM(RAM_aobject_screen+physical)<<8)|RAM(RAM_aobject_xcoord+physical);
    int y=RAM(RAM_aobject_ycoord+physical),kind=RAM(RAM_aobject_pointer+physical);
    if(s_sources[owner][object].frame!=s_source_frame) {
        if(!s_sources[owner][object].frame || s_source_frame-s_sources[owner][object].frame>4 ||
           s_sources[owner][object].kind!=kind || abs(x-s_sources[owner][object].x)>64 || abs(y-s_sources[owner][object].y)>64)
            s_sources[owner][object].generation++;
        s_sources[owner][object].frame=s_source_frame;s_sources[owner][object].kind=kind;
        s_sources[owner][object].x=x;s_sources[owner][object].y=y;
    }
    p->source=((uint64_t)s_sources[owner][object].generation<<32)|(unsigned)(1+object+owner*256);
    p->root_x=x;p->root_y=(int16_t)y;
}

static int s_enabled;
/* The page being built (not part of the saved record: a state loaded between two parts of a page just keeps
 * the game's own list for that page). */
static int     s_ov, s_ov_slot;            /* the sprite loop stopped at the 64th OAM slot, in this object's draw */
static int     s_hud_extra;                /* the health bars were drawn by the host */
static uint8_t s_drawn[32];                /* objects the game's own draw reached */
static int     s_bp_emit, s_bp_hidden;     /* parts another mod (the backports) added this page: written to OAM / listed only */
static uint8_t s_dead[MM2_MAX_PARTS];      /* parts of the object the game's page cut short: replaced by the host's full draw */
static uint64_t s_stat[16]; /* 0 parts, 1 phantoms hidden, 2 overflow, 3 latches, 4 hud parts, 5 foreign, 6.. flicker (below) */

enum { ST_PARTS, ST_PHANTOMS, ST_OVERFLOW, ST_LATCHES, ST_HUD, ST_FOREIGN,
       ST_OAM_FULL,      /* pages whose sprite loop stopped at the 64th OAM slot (the game's own flicker) */
       ST_EXTRA_OBJ,     /* objects the game did not draw (or drew in part) that the host drew */
       ST_EXTRA_PARTS,   /* their parts */
       ST_EXTRA_BAR,     /* pages whose health bars the host drew */
       ST_EXTRA_FAIL };  /* isolated scopes or calls that failed */

/* Mega Man (object slot 0) at the last latch: parts the game wrote to OAM, parts in the wide list, and the OAM
 * slots whose entry differs from the part that claims them (tile, attribute, Y or an in-range X). */
static int s_mm_emit, s_mm_total, s_mism;
void mm2_sprites_pose(int *emit, int *total, int *mism) { *emit = s_mm_emit; *total = s_mm_total; *mism = s_mism; }

static int s_latched_cut;      /* the page latched at the last OAM DMA stopped at the 64th slot (s_ov belongs to the page being built) */
int mm2_sprites_page_cut(void) { return s_latched_cut; }

uint64_t mm2_sprites_stat(int which) { return which >= 0 && which < 16 ? s_stat[which] : 0; }

void mm2_sprites_reset(void) {
    s_scene_stage = 0;
    memset(&s_b, 0, sizeof s_b);
    for (int i = 0; i < 64; i++) s_b.owner[i] = -1;
    s_b.cur = -1;
    memset(&g_mm2_frame, 0, sizeof g_mm2_frame);
    g_mm2_frame.version = 8;
    memset(s_stat, 0, sizeof s_stat);
}

static void page_reset(void) {
    s_source_frame++;
    s_b.count = 0;
    s_b.hud_count = 0;
    for (int i = 0; i < 64; i++) s_b.owner[i] = -1;
    s_b.cur = -1;
    s_b.z00_restore = 0;
    s_ov = 0;
    s_hud_extra = 0;
    s_bp_emit = s_bp_hidden = 0;
    memset(s_drawn, 0, sizeof s_drawn);
    memset(s_dead, 0, sizeof s_dead);
}

/* ---- hook sites (game.toml) ---- */

static int sprites_init_hook(uint16_t addr) {
    (void)addr;
    page_reset();
    return 0;
}

static int s_sprites_calls;
int  mm2_scene_get(void) { return s_scene_stage; }
void mm2_scene_set(int on) { s_scene_stage = on == MM2_SCENE_MENU ? MM2_SCENE_MENU : on != 0; }

/* The scene is a stage from the stage's start ($80AB) or any _sprites call (all callers are stage code:
 * the main loop, scrolling, item pickups, the teleport beam, bosses, death) until the game enters a
 * scene of its own: stage select, the pause menu, the Wily castle, the title, game over, the weapon
 * get, the ending or the credits (the jump tables of banks $0D and $09).  Water frames that skip
 * _sprites keep the scene; the pause menu ends it until the next _sprites. */
static int scene_on_hook(uint16_t addr) {
    (void)addr;
    s_scene_stage = 1;
    return 0;
}
/* The pause menu (bank $0D jump table, _open_menu) draws its window into the nametable over the stage, hides the
 * sprites and leaves the stage frozen: the wide view keeps the stage around it.  Only a stage can be paused. */
static int scene_menu_hook(uint16_t addr) {
    (void)addr;
    if (s_scene_stage) s_scene_stage = MM2_SCENE_MENU;
    return 0;
}
static int scene_off_hook(uint16_t addr) {
    (void)addr;
    s_scene_stage = 0;
    return 0;
}

static int sprites_hook(uint16_t addr) {
    (void)addr;
    s_sprites_calls++;
    s_scene_stage = 1;
    return 0;
}

/* An object's world X.  A vertical screen transition bumps Mega Man's screen id (INC/DEC aobject_screen,
 * home/scrolling_mapset.asm _start/_end_scrolling_mapset) BEFORE the scroll and the camera's own id after it.  The
 * screens of a shaft are stacked, not side by side: his column is the camera's, whatever his screen id says
 * meanwhile.  Taking the id literally put him a whole screen to the right (and hid his OAM parts as "phantoms")
 * for the scroll. */
static int object_world_x(int slot, int cam) {
    int obj = RAM(RAM_aobject_screen + slot) << 8 | RAM(RAM_aobject_xcoord + slot);
    if (mm2_native_arena()) return cam + ((obj - cam) & 255);
    int d = (obj >> 8) - (cam >> 8);
    if (slot == 0 && (RAM(RAM_zscroll_direction) & 1) && (d == 1 || d == -1)) obj = (cam & ~255) | (obj & 255);   /* one screen: the transition's own bump */
    if(slot==0 && mm2_coop_enabled() && RAM(RAM_zscroll_direction) && !(RAM(RAM_zscroll_direction)&1))
        obj=cam+((obj-cam)&255);
    return obj + mm2_pipi_entry_offset(slot, cam);
}

static int object_begin_hook(uint16_t addr) {
    (void)addr;
    CycModRegs r;
    cyc_mod_regs(&r);
    int slot = r.x & 0x1F;
    s_b.cam = camera16();
    s_b.object_rel = object_world_x(slot, s_b.cam) - s_b.cam;
    s_drawn[slot] = 1;
    s_b.cur = -1;
    return 0;
}

static int clipped_press_y(int slot,int y) {
    if(mm2_coop_enabled() && slot>=16 && slot<32 && RAM(RAM_aobject_pointer+slot)==0x30) {
        int base=RAM(RAM_aobject_ycoord+slot);
        /* Press chains extend upward from the crusher. An 8-bit negative
         * sprite offset must not turn into a visible chain at the bottom. */
        int true_y=base+(int8_t)(y-base);
        if(true_y<0 || true_y>=240)return 0xF8;
    }
    return y;
}

static int part_hook(uint16_t addr) {
    (void)addr;
    CycModRegs r;
    cyc_mod_regs(&r);
    int slot_off = r.x, offset = (int8_t)r.a;
    if (s_b.count >= MM2_MAX_PARTS) {
        s_stat[ST_OVERFLOW]++;
        s_b.cur = -1;
        return 0;
    }
    Mm2Part *p = &s_b.parts[s_b.count];
    p->character_key=0;
    source_part(p,RAM(RAM_zsprites_pointer)&31);
    int rel = s_b.object_rel + offset;
    p->rel = (int16_t)rel;
    p->tile = RAM(RAM_OAM + 1 + slot_off);
    p->y = (uint8_t)clipped_press_y(RAM(RAM_zsprites_pointer)&31,RAM(RAM_OAM + slot_off));
    p->attr = RAM(RAM_OAM + 2 + slot_off);
    if(RAM(RAM_zcurrent_stage)==1)p->attr|=0x20;
    p->key = (uint8_t)(slot_off >> 2);
    p->flags = mm2_proto_death_particle(RAM(RAM_zsprites_pointer) & 0x1F) ? MM2_PART_CHARACTER_EFFECT : 0;
    p->seat = (uint8_t)mm2_coop_seat();
    int pickup=mm2_proto_pickup_flags(RAM(RAM_zsprites_pointer));
    if(pickup) { p->flags=(uint8_t)(p->flags|pickup); p->seat=(uint8_t)mm2_proto_pickup_seat(RAM(RAM_zsprites_pointer)); }
    p->slot = 0xFF;
    s_b.objslot[s_b.count] = RAM(RAM_zsprites_pointer) & 0x1F;
    s_b.cur = s_b.count++;
    s_stat[ST_PARTS]++;
    /* The game writes x = (object X - camera X) & 255 + offset if that does not
     * carry.  If that lands anywhere but the true column, force its hidden
     * path (offset +127, X 255: carry), so no phantom takes an OAM slot.  Only with widened spawns:
     * with 4:3 spawns the guest's OAM is the stock game's, phantoms included (the compositor draws
     * the parts list, not the OAM). */
    uint8_t z00 = RAM(0x00);
    int native = z00 + offset;
    if (g_mm2_spawns == MM2_SPAWN_WIDENED && (g_mm2_view_width > 256 || mm2_coop_enabled()) && native >= 0 && native <= 255 && native != rel) {
        s_b.z00 = z00;
        s_b.z00_restore = 1;
        POKE(0x00, 0xFF);
        r.a = 0x7F;
        r.p &= (uint8_t)~0x80;      /* the BMI after CLC tests N of the offset just loaded */
        cyc_mod_set_regs(&r);
        s_stat[ST_PHANTOMS]++;
    }
    return 0;
}

static int part_emit_hook(uint16_t addr) {
    (void)addr;
    if (s_b.cur < 0) return 0;
    CycModRegs r;
    cyc_mod_regs(&r);
    s_b.parts[s_b.cur].flags |= MM2_PART_EMITTED;
    if ((r.x >> 2) < 64) s_b.owner[r.x >> 2] = s_b.cur;
    return 0;
}

static int part_join_hook(uint16_t addr) {
    (void)addr;
    if (s_b.z00_restore) {
        POKE(0x00, s_b.z00);
        s_b.z00_restore = 0;
    }
    return 0;
}

static int hud_bar_hook(uint16_t addr) {
    (void)addr;
    CycModRegs r;
    cyc_mod_regs(&r);
    if (s_b.hud_count < 4) s_b.hud_start[s_b.hud_count++] = r.x >> 2;
    return 0;
}

static int s_add_obj = -1;
void mm2_sprites_set_object(int slot) { s_add_obj = slot; }
int mm2_sprites_add_native(int rel, int y, int tile, int attr, int oam_slot, int key) {
    if (!s_enabled || cyc_mod_isolated()) return -1;     /* never from an isolated call (the 4:3-spawn previews) */
    if (s_b.count >= MM2_MAX_PARTS) {
        s_stat[ST_OVERFLOW]++;
        return -1;
    }
    Mm2Part *p = &s_b.parts[s_b.count];
    p->character_key=0;
    p->rel = (int16_t)rel;
    int obj = s_add_obj >= 0 ? s_add_obj : RAM(RAM_zsprites_pointer) & 0x1F;
    source_part(p,obj);
    p->y = (uint8_t)clipped_press_y(obj,y);
    p->tile = (uint8_t)tile;
    p->attr = (uint8_t)attr;
    p->key = (uint8_t)key;
    /* Air Man applies background priority to all object sprites after the
     * native pass. Host parts have no OAM slot for that final update. */
    if(RAM(RAM_zcurrent_stage)==1)p->attr|=0x20;
    p->flags = oam_slot >= 0 ? MM2_PART_EMITTED : 0;
    p->seat = (uint8_t)mm2_coop_seat();
    if (mm2_proto_death_particle(obj) || (mm2_proto_character() && mm2_charge_kind(obj)))
        p->flags |= MM2_PART_CHARACTER_EFFECT;
    int pickup_obj=s_add_obj>=0?s_add_obj:RAM(RAM_zsprites_pointer);
    int pickup=mm2_proto_pickup_flags(pickup_obj);
    if(pickup) { p->flags=(uint8_t)(p->flags|pickup); p->seat=(uint8_t)mm2_proto_pickup_seat(pickup_obj); }
    p->slot = 0xFF;
    if (oam_slot >= 0) s_bp_emit++; else s_bp_hidden++;
    s_b.objslot[s_b.count] = (uint8_t)(s_add_obj >= 0 ? s_add_obj : RAM(RAM_zsprites_pointer) & 0x1F);
    if (oam_slot >= 0 && oam_slot < 64) s_b.owner[oam_slot] = s_b.count;
    s_b.count++;
    s_stat[ST_PARTS]++;
    return s_b.count - 1;
}

void mm2_sprites_set_part_tile(int part, int tile) {
    if (!s_enabled || part < 0 || part >= s_b.count) return;
    s_b.parts[part].tile = (uint8_t)tile;
}

void mm2_sprites_mark_character(int part,int key) {
    if (s_enabled && part >= 0 && part < s_b.count) {
        s_b.parts[part].flags |= MM2_PART_CHARACTER;
        s_b.parts[part].character_key=(uint16_t)key;
    }
}
void mm2_sprites_mark_pickup(int part,int flags,int seat) {
    if(s_enabled && part>=0 && part<s_b.count) {
        s_b.parts[part].flags=(uint8_t)(s_b.parts[part].flags|flags);
        s_b.parts[part].seat=(uint8_t)seat;
    }
}

static int cmp_key(const void *a, const void *b) {
    const Mm2Part *p = a, *q = b;
    if (p->key != q->key) return p->key < q->key ? -1 : 1;
    return 0;
}

/* ---- flicker-free: the parts the game's own 64-slot page cannot hold ----
 *
 * _sprites (home/sprites.asm) builds the OAM page object by object and STOPS at the 64th slot (_draw_max), so a
 * crowded frame loses the objects it had not reached.  To spread the loss over frames it alternates its order with
 * the frame's parity: Mega Man's objects, the enemies, the health bars on even frames; the bars, the enemies
 * backwards, Mega Man's objects backwards on odd ones.  That is the flicker.  (The PPU's eight-sprites-a-line limit
 * is a different, hardware, flicker; the wide compositor draws from its own list and has no such limit.)
 *
 * The compositor can draw every part.  What it lacks are the parts of the objects the page never got to: this
 * pass asks the game to draw them, in an isolated call (a scratch machine, restored bit for bit: the guest's RAM,
 * OAM and cycles are exactly the stock game's), with the camera placed so the object stands at X $80 and its OAM X
 * is exact, then reads the parts from the scratch OAM, the way the 4:3-spawn previews do.  The list is then
 * ordered by object, not by the frame's parity: the health bars and the game's own overlays on top, Mega Man's
 * objects (his weapons) above the enemies and items, each object's parts in the game's order. */
enum {
    GUEST_DRAW_MM = 0xCDE7,         /* _draw_megaman_with_animation: X = $2B (a slot below $10) */
    GUEST_DRAW_ENEMY = 0xCEF9,      /* _draw_enemies_with_animation */
    GUEST_DRAW_MM_STILL = 0xCD97,   /* ..._without_animation: for an object whose timers the page already advanced */
    GUEST_DRAW_ENEMY_STILL = 0xCDBF,
    GUEST_DRAW_BAR = 0xCF5D,        /* _draw_bar: the health and weapon bars, from OAM index $06 */
    RAM_zoam_index = 0x06,
    RAM_ztime_stopper = 0xAA,
    RAM_znmi_frame = 0x1C,
    RAM_aanim_lower = 0x0680,
    RAM_aanim_upper = 0x06A0,
    STAGE_AIRMAN = 1,               /* constants/stage.asm */
};

/* the frameset timers an object the page did not reach has, kept here so it animates between frames */
static struct { uint8_t valid, pointer, lower, upper; } s_shadow[32];

static int draw_max_hook(uint16_t addr) {
    (void)addr;
    s_ov = 1;
    s_ov_slot = RAM(RAM_zsprites_pointer) & 0x1F;
    return 0;
}

void mm2_sprites_character_overflow(int obj) { s_ov = 1; s_ov_slot = obj; }

static void add_extra_part(int rel, int y, int tile, int attr, int slot, int flags) {
    if (s_b.count >= MM2_MAX_PARTS) { s_stat[ST_OVERFLOW]++; return; }
    /* Air Man's stage: _draw_sprites_done sets the behind-background bit of every object part of the page (not the
     * health bars), so the host-drawn parts of the objects the page did not reach carry it too */
    if (RAM(RAM_zcurrent_stage) == STAGE_AIRMAN && !(flags & MM2_PART_HUD)) attr |= 0x20;
    Mm2Part *p = &s_b.parts[s_b.count];
    p->character_key=0;
    p->rel = (int16_t)rel;
    p->y = (uint8_t)y;
    source_part(p,slot);
    p->tile = (uint8_t)tile;
    p->attr = (uint8_t)attr;
    p->key = 0;
    p->flags = (uint8_t)(flags | (mm2_proto_death_particle(slot) ||
        (mm2_proto_character() && mm2_charge_kind(slot)) ? MM2_PART_CHARACTER_EFFECT : 0));
    p->seat = (uint8_t)mm2_coop_seat();
    int pickup=mm2_proto_pickup_flags(slot);
    if(pickup) { p->flags=(uint8_t)(p->flags|pickup); p->seat=(uint8_t)mm2_proto_pickup_seat(slot); }
    p->slot = 0xFF;
    s_b.objslot[s_b.count] = (uint8_t)slot;
    s_b.count++;
    s_stat[ST_EXTRA_PARTS]++;
}

int mm2_sprites_character_extra(int rel, int y, int tile, int attr, int obj) {
    int part = s_b.count;
    /* Only the replacement body uses the sheet's six-color palette. Native
     * charged shots retain their palette (or the owning character's tint). */
    add_extra_part(rel, y, tile, attr, obj, obj == 0 ? MM2_PART_CHARACTER : 0);
    return s_b.count > part ? part : -1;
}
int mm2_sprites_world_extra(int rel,int y,int tile,int attr) {
    int part=s_b.count;add_extra_part(rel,y,tile,attr,31,0);
    if(s_b.count>part) { s_b.parts[part].flags=MM2_PART_EMITTED; s_b.parts[part].seat=0; }
    return s_b.count>part;
}

static int call_routine(uint16_t routine, int x) {
    CycModRegs r;
    cyc_mod_regs(&r);
    r.x = (uint8_t)x;
    return cyc_mod_call(routine, &r);
}

static void flicker_complete_page(void) {
    if (!s_ov) return;
    s_stat[ST_OAM_FULL]++;
    if (!g_mm2_flicker_free || !s_enabled || cyc_mod_isolated() || RAM(RAM_ztime_stopper) != 0 ||
        s_b.count >= MM2_MAX_PARTS - 16 || s_scene_stage != MM2_SCENE_STAGE)
        return;      /* a time stopper's loops draw other variants: that page stays the game's own */
    int even = !(RAM(RAM_znmi_frame) & 1);
    int cam = camera16();
    int todo[32], n = 0;
    for (int s = 0; s < 32; s++) {
        if (!(RAM(RAM_aobject_flag + s) & 0x80)) { s_shadow[s].valid = 0; continue; }
        if (s_drawn[s] && s != s_ov_slot) { s_shadow[s].valid = 0; continue; }     /* the page drew it: its own timers rule */
        todo[n++] = s;
    }
    if (!n && !even) return;
    if (!cyc_mod_isolate_begin()) { s_stat[ST_EXTRA_FAIL]++; return; }
    int orig = s_b.count;
    for (int i = 0; i < n; i++) {
        int s = todo[i], still = s == s_ov_slot;
        uint16_t routine = s < 0x10 ? (still ? GUEST_DRAW_MM_STILL : GUEST_DRAW_MM)
                                    : (still ? GUEST_DRAW_ENEMY_STILL : GUEST_DRAW_ENEMY);
        if (!still && s_shadow[s].valid && s_shadow[s].pointer == (RAM(RAM_aobject_pointer + s) & 0xFF)) {
            cyc_mod_poke((uint16_t)(RAM_aanim_lower + s), s_shadow[s].lower);
            cyc_mod_poke((uint16_t)(RAM_aanim_upper + s), s_shadow[s].upper);
        }
        cyc_mod_poke(RAM_zsprites_pointer, (uint8_t)s);
        cyc_mod_poke(RAM_zoam_index, 0);
        cyc_mod_poke(RAM_zscreen_xcoord, (uint8_t)(RAM(RAM_aobject_xcoord + s) - 0x80));   /* the object stands at X $80 */
        if (!call_routine(routine, s)) { s_stat[ST_EXTRA_FAIL]++; break; }
        if (!still) {
            s_shadow[s].valid = 1;
            s_shadow[s].pointer = (uint8_t)(RAM(RAM_aobject_pointer + s) & 0xFF);
            s_shadow[s].lower = cyc_mod_peek((uint16_t)(RAM_aanim_lower + s));
            s_shadow[s].upper = cyc_mod_peek((uint16_t)(RAM_aanim_upper + s));
        }
        int world = object_world_x(s, cam), parts = cyc_mod_peek(RAM_zoam_index) / 4, got = 0;
        if (parts && mm2_proto_extra(s, world - cam)) got = 1;
        else for (int q = 0; q < parts; q++) {
            int y = clipped_press_y(s,cyc_mod_peek((uint16_t)(RAM_OAM + q * 4)));
            if (y >= 0xEF) continue;
            add_extra_part(world - cam + (cyc_mod_peek((uint16_t)(RAM_OAM + 3 + q * 4)) - 0x80), y,
                           cyc_mod_peek((uint16_t)(RAM_OAM + 1 + q * 4)), cyc_mod_peek((uint16_t)(RAM_OAM + 2 + q * 4)), s, 0);
            got++;
        }
        if (still) {          /* the parts the page did write for this object are redrawn here in full */
            for (int k = 0; k < orig; k++) if (s_b.objslot[k] == s && !(s_b.parts[k].flags & MM2_PART_HUD)) s_dead[k] = 1;
        }
        if (got || !still) s_stat[ST_EXTRA_OBJ]++;
    }
    if (even) {
        /* on even frames the bars come last: not reached, or cut short by the 64th slot */
        cyc_mod_poke(RAM_zoam_index, 0);
        if (call_routine(GUEST_DRAW_BAR, 0)) {
            int parts = cyc_mod_peek(RAM_zoam_index) / 4;
            for (int q = 0; q < parts; q++) {
                int y = cyc_mod_peek((uint16_t)(RAM_OAM + q * 4));
                if (y >= 0xEF) continue;
                add_extra_part(cyc_mod_peek((uint16_t)(RAM_OAM + 3 + q * 4)), y, cyc_mod_peek((uint16_t)(RAM_OAM + 1 + q * 4)),
                               cyc_mod_peek((uint16_t)(RAM_OAM + 2 + q * 4)), 0xFF, MM2_PART_HUD);
            }
            s_hud_extra = 1;
            s_stat[ST_EXTRA_BAR]++;
        } else {
            s_stat[ST_EXTRA_FAIL]++;
        }
    }
    cyc_mod_isolate_end();
}

/* MM2_OAM_PROBE=FILE: one CSV line per page the game builds (stock or modded: the observers run with the mod off),
 * to measure how often the 64-slot page fills and what fills it: frame parity, OAM slots used, objects alive. */
static FILE *s_probe, *s_probe_dma;
static int   s_probe_init;
static long  s_probe_n;
static void probe_close(void) { if (s_probe) fclose(s_probe); if (s_probe_dma) fclose(s_probe_dma); s_probe = s_probe_dma = NULL; }
static int probe_wanted(void) {
    if (!s_probe_init) {
        s_probe_init = 1;
        const char *p = getenv("MM2_OAM_PROBE");
        if (p && *p && (s_probe = fopen(p, "w")) != NULL) {
            fputs("page,nmi_parity,oam_used,full,full_slot,alive,time_stopper,wide_parts\n", s_probe);
            char dma[600];
            snprintf(dma, sizeof dma, "%s.dma", p);
            s_probe_dma = fopen(dma, "w");
            if (s_probe_dma) fputs("dma,oam_visible,wide_parts,margin_parts,bp_emitted,bp_listed_only\n", s_probe_dma);
            atexit(probe_close);
        }
    }
    return s_probe != NULL;
}

static int sprites_done_hook(uint16_t addr) {
    (void)addr;
    if (s_probe) {
        int alive = 0;
        for (int s = 0; s < 32; s++) alive += (RAM(RAM_aobject_flag + s) & 0x80) != 0;
        fprintf(s_probe, "%ld,%d,%d,%d,%d,%d,%d,%d\n", s_probe_n++, RAM(RAM_znmi_frame) & 1, RAM(RAM_zoam_index) / 4, s_ov,
                s_ov ? s_ov_slot : -1, alive, RAM(RAM_ztime_stopper) != 0, s_b.count);
    }
    flicker_complete_page();
    mm2_coop_overflow_draw();
    return 0;
}

/* The draw order of the flicker-free list: the health bars and overlays (key 0), then the objects by slot: Mega
 * Man's first, so he is never behind an enemy, then his weapons, then enemies and items. */
static void flicker_free_order(Mm2Frame *f, int n, int nobj) {
    for (int i = 0; i < n; i++) {
        Mm2Part *p = &f->parts[i];
        p->key = (uint8_t)(i < nobj && s_b.objslot[i] < 32 && !(p->flags & MM2_PART_HUD) ? 1 + s_b.objslot[i] : 0);
    }
    for (int i = 1; i < n; i++) {         /* stable: each object keeps the game's own order of its parts */
        Mm2Part t = f->parts[i];
        int j = i - 1;
        while (j >= 0 && f->parts[j].key > t.key) { f->parts[j + 1] = f->parts[j]; j--; }
        f->parts[j + 1] = t;
    }
}

/* The OAM page is final: latch it with the list, the camera and the run. */
static int oam_dma_hook(uint16_t addr) {
    (void)addr;
    Mm2Frame *f = &g_mm2_frame;
    f->stage = (uint8_t)mm2_coop_world_stage();
    f->native_arena = (uint8_t)mm2_native_arena();
    /* Dragon and Guts Tank draw and scroll their bodies in the native
     * background. Their actor coordinates still belong to the stage. */
    f->native_background=(uint8_t)(s_scene_stage==MM2_SCENE_STAGE &&
        (mm2_coop_scene_active() ||
        ((f->stage==8 || f->stage==10 || f->stage==12) &&
         RAM(RAM_zcurrent_boss)==f->stage && RAM(RAM_zboss_ai_pointer)!=0)));
    f->scroll_direction = RAM(RAM_zscroll_direction);
    /* in the pause menu the camera is the one the stage was paused at: _open_menu moves $20/$1F for its own
     * drawing (Quick Man's beam rooms, the Wily boss rooms), which is not where the stage is */
    if (s_scene_stage != MM2_SCENE_MENU || !f->valid) f->cam = camera16();
    f->valid = 1;
    f->run_start = RAM(RAM_zstart_scrolling_mapset);
    f->run_end = RAM(RAM_zend_scrolling_mapset);
    f->scroll_index = RAM(0x38);
    f->gameplay = s_sprites_calls > 0;
    f->stage_on = (uint8_t)s_scene_stage;
    s_latched_cut = s_ov;
    s_sprites_calls = 0;
    /* The wide view's rooms: the run joined to the rooms its doors open into.  With the sprite list alone (the
     * No sprite flicker feature, no widescreen) there is no wide view: the run's own screens, and no stage data. */
    f->comp_left = f->run_start;
    f->comp_right = f->run_end;
    if (g_mm2_enabled) {
        int cl, cr;
        mm2_world_component(f->stage, f->scroll_index, f->run_start, f->run_end, &cl, &cr);
        /* the run's own screens when the table index lags the run for a frame (the end of a vertical transition) */
        if ((f->cam >> 8) < cl || (f->cam >> 8) > cr) { cl = f->run_start; cr = f->run_end; }
        f->comp_left = (uint8_t)cl;
        f->comp_right = (uint8_t)cr;
    }
    f->next_comp_left = f->comp_left;
    f->next_comp_right = f->comp_right;
    f->next_start = f->run_start;
    f->next_end = f->run_end;
    f->next_screen = (uint8_t)(f->cam >> 8);
    if (g_mm2_enabled && (f->scroll_direction & 1)) {
        int ns, ne, sc;
        /* second half of the transition: the camera is in the run scrolled into, the run registers still name the one left */
        if (mm2_world_vertical_arrived(f->stage, f->scroll_index, f->scroll_direction == 3 ? 3 : 1, f->cam >> 8,
                                       f->run_start, f->run_end, &ns, &ne)) {
            int cl, cr;
            mm2_world_component(f->stage, f->scroll_index + (f->scroll_direction == 3 ? 1 : -1), ns, ne, &cl, &cr);
            f->run_start = f->next_start = (uint8_t)ns;
            f->run_end = f->next_end = (uint8_t)ne;
            f->comp_left = f->next_comp_left = (uint8_t)cl;
            f->comp_right = f->next_comp_right = (uint8_t)cr;
        } else if (mm2_world_vertical_target(f->stage, f->scroll_index, f->scroll_direction == 3 ? 3 : 1, f->cam >> 8,
                                      f->run_start, f->run_end, &ns, &ne, &sc)) {
            f->next_start = (uint8_t)ns;
            f->next_end = (uint8_t)ne;
            f->next_screen = (uint8_t)sc;
            { int cl, cr; mm2_world_component(f->stage, f->scroll_index + (sc < f->run_start ? -1 : 1), ns, ne, &cl, &cr); f->next_comp_left = (uint8_t)cl; f->next_comp_right = (uint8_t)cr; }
        }
    }
    memcpy(f->oam, mm2_ram + RAM_OAM, 256);
    if (s_probe_dma) {       /* what the PPU gets: visible OAM entries, against the parts the wide list has (the margin ones are not in OAM) */
        static long dma_n;
        int vis = 0, margin = 0;
        for (int s = 0; s < 64; s++) vis += f->oam[s * 4] < 0xEF;
        for (int i = 0; i < s_b.count; i++) margin += !(s_b.parts[i].flags & MM2_PART_EMITTED) && s_b.parts[i].y < 0xEF;
        fprintf(s_probe_dma, "%ld,%d,%d,%d,%d,%d\n", dma_n++, vis, s_b.count, margin, s_bp_emit, s_bp_hidden);
    }
    int n = 0;
    for (int i = 0; i < s_b.count && n < MM2_MAX_PARTS; i++) f->parts[n++] = s_b.parts[i];
    /* slots no object routine wrote: the health bars, READY, ... */
    uint8_t hud[64] = { 0 };
    for (int h = 0; h < s_b.hud_count; h++)
        for (int k = 0; k < 7; k++) if (s_b.hud_start[h] + k < 64) hud[s_b.hud_start[h] + k] = 1;
    uint16_t phantoms = 0;
    for (int s = 0; s < 64 && n < MM2_MAX_PARTS; s++) {
        if (s_b.owner[s] >= 0) continue;
        const uint8_t *o = f->oam + s * 4;
        if (o[0] >= 0xEF) continue;
        if (s_hud_extra && hud[s]) continue;      /* the host drew the whole bars (flicker-free): not the cut ones */
        Mm2Part *p = &f->parts[n++];
        p->character_key=0;
        p->source=0;p->root_x=p->root_y=0;
        p->y = o[0];
        p->tile = o[1];
        p->attr = o[2];
        p->rel = o[3];
        p->key = (uint8_t)s;
        p->flags = hud[s] ? MM2_PART_HUD : MM2_PART_FOREIGN;
        p->seat = 0;
        p->slot = (uint8_t)s;
        s_stat[hud[s] ? ST_HUD : ST_FOREIGN]++;
    }
    f->count = (uint16_t)n;
    f->phantoms = phantoms;
    s_mm_emit = s_mm_total = s_mism = 0;
    for (int i = 0; i < s_b.count; i++)
        if (s_b.objslot[i] == 0) { s_mm_total++; if (s_b.parts[i].flags & MM2_PART_EMITTED) s_mm_emit++; }
    for (int s = 0; s < 64; s++) {
        int pi = s_b.owner[s];
        if (pi < 0) continue;
        const uint8_t *o = f->oam + s * 4;
        Mm2Part *p = &s_b.parts[pi];
        /* the attribute can still change after the part hook (the behind-background bit of some stages): the page
         * the PPU gets is the truth for what the part looks like; the copy already in f->parts is updated too */
        p->attr = o[2];
        if (pi < n) {                                /* f->parts[0..s_b.count) is s_b.parts in order */
            f->parts[pi].attr = o[2];
            f->parts[pi].slot = (uint8_t)s;
            /* Without the widescreen the picture is the console's: a part the game wrote is where its OAM entry is
             * (a part the game wraps to the other edge stays there, as on the hardware), not at its true position. */
            if (!g_mm2_enabled) f->parts[pi].rel = o[3];
        }
        if (o[0] != p->y || o[1] != p->tile || o[2] != p->attr || (p->rel >= 0 && p->rel <= 255 && o[3] != (uint8_t)p->rel)) s_mism++;
    }
    for (int i = 0; i < s_b.count && i < n; i++) if (s_dead[i]) f->parts[i].y = 0xFF;
    if (g_mm2_flicker_free) flicker_free_order(f, n, s_b.count < n ? s_b.count : n);
    else qsort(f->parts, (size_t)n, sizeof f->parts[0], cmp_key);
    s_stat[ST_LATCHES]++;
    return 0;
}

/* ---- configuration ---- */

static const struct { const char *id; } SITES[] = {
    { "mm2.widescreen.draw-max" },     { "mm2.widescreen.sprites-done" },
    { "mm2.widescreen.sprites-init" }, { "mm2.widescreen.sprites" }, { "mm2.widescreen.object-begin" },
    { "mm2.widescreen.part" },         { "mm2.widescreen.part-emit" }, { "mm2.widescreen.part-join" },
    { "mm2.widescreen.hud-bar" },      { "mm2.widescreen.oam-dma" },
    { "mm2.widescreen.scene-on" },     { "mm2.widescreen.scene-stage-select" }, { "mm2.widescreen.scene-menu" },
    { "mm2.widescreen.scene-castle" }, { "mm2.widescreen.scene-intro" },        { "mm2.widescreen.scene-game-over" },
    { "mm2.widescreen.scene-ending" }, { "mm2.widescreen.scene-get-weapon" },   { "mm2.widescreen.scene-staff-roll" },
    { "mm2.widescreen.scene-credit-init" }, { "mm2.widescreen.scene-credit" },
};

void mm2_sprites_configure(int enabled) {
    s_enabled = enabled;
    /* The character switch asks for the scene, so solo play with the character mod keeps track of it even while the
     * picture is the console's own (Mega Man standing, widescreen off). */
    int scene = enabled || mm2_proto_available();
    for (size_t i = 0; i < sizeof SITES / sizeof SITES[0]; i++) {
        const char *name = SITES[i].id + sizeof "mm2.widescreen." - 1;
        nes_mod_set_function_hook_enabled(SITES[i].id, !strncmp(name, "scene-", 6) || !strcmp(name, "sprites") ? scene : enabled);
    }
    if (probe_wanted()) {     /* the measuring observers also run with the mod off (they change nothing) */
        nes_mod_set_function_hook_enabled("mm2.widescreen.draw-max", 1);
        nes_mod_set_function_hook_enabled("mm2.widescreen.sprites-done", 1);
        nes_mod_set_function_hook_enabled("mm2.widescreen.sprites-init", 1);
        nes_mod_set_function_hook_enabled("mm2.widescreen.oam-dma", 1);
    }
}

/* ---- save states: the latched frame the next picture is drawn from ---- */

/* The record: the latched frame and the page being built.  A frame boundary can fall inside _sprites (a lag
 * frame), between two parts of an object, so the page (current object, parts so far, the $00 the part hook
 * changed) is part of the state: a loaded state must make the same hide-or-emit decisions as the run it came from. */
typedef struct {
    Mm2Frame  frame;
    PageState page;
    int32_t   sprites_calls;
    uint32_t  magic;
} FrameRecord;
enum { FRAME_RECORD_MAGIC = 0x50473034 };

static int save_frame(uint8_t *data, int cap) {
    if (cap < (int)sizeof(FrameRecord)) return -1;
    static FrameRecord r;
    memset(&r, 0, sizeof r);
    g_mm2_frame.z00_restore = (uint8_t)s_b.z00_restore;
    g_mm2_frame.z00 = s_b.z00;
    r.frame = g_mm2_frame;
    r.page = s_b;
    /* Presentation history is host-local and must not enter a peer digest or
     * become dependent on interpolation being enabled during a replay. */
    for(int i=0;i<MM2_MAX_PARTS;i++) {
        r.frame.parts[i].source=r.page.parts[i].source=0;
        r.frame.parts[i].root_x=r.page.parts[i].root_x=0;
        r.frame.parts[i].root_y=r.page.parts[i].root_y=0;
    }
    r.sprites_calls = s_sprites_calls;
    r.magic = FRAME_RECORD_MAGIC;
    memcpy(data, &r, sizeof r);
    return (int)sizeof r;
}
/* The character source keys are part of the current-build presentation state.
 * Reject a different record layout before any state is applied. */
static int validate_frame(const uint8_t *data, int len) {
    if(!data || len!=sizeof(FrameRecord))return 0;
    FrameRecord r;memcpy(&r,data,sizeof r);
    return r.magic==FRAME_RECORD_MAGIC && r.frame.version==8 && r.frame.native_arena<=1 && r.frame.native_background<=1 && r.frame.count<=MM2_MAX_PARTS &&
        r.page.count>=0 && r.page.count<=MM2_MAX_PARTS;
}
static int load_frame(const uint8_t *data, int len) {
    uint32_t version = 0;
    memset(&g_mm2_frame, 0, sizeof g_mm2_frame);
    g_mm2_frame.version = 8;
    page_reset();
    s_sprites_calls = 0;
    if (len == (int)sizeof(FrameRecord)) {
        static FrameRecord r;
        memcpy(&r, data, sizeof r);
        memcpy(&version, &r.frame, sizeof version);
        if (version == 8 && r.magic == FRAME_RECORD_MAGIC) {
            g_mm2_frame = r.frame;
            s_b = r.page;
            s_sprites_calls = r.sprites_calls;
            return 1;
        }
    } else if (len == (int)sizeof g_mm2_frame) {
        memcpy(&version, data, sizeof version);
        if (version == 8) memcpy(&g_mm2_frame, data, sizeof g_mm2_frame);
    }
    s_b.z00_restore = g_mm2_frame.z00_restore;   /* a state taken inside a part the hook had changed */
    s_b.z00 = g_mm2_frame.z00;
    return 1;
}

void mm2_sprites_register(void) {
    if (!nes_mod_register_function_entry_plugin("mm2.widescreen.sprites-init", 0xCC6C, sprites_init_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.draw-max", 0xCEF7, draw_max_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.sprites-done", 0xCCE5, sprites_done_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.sprites", 0xCC77, sprites_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.object-begin", 0xCE69, object_begin_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.part", 0xCECE, part_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.part-emit", 0xCEE2, part_emit_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.part-join", 0xCEED, part_join_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.hud-bar", 0xCFA8, hud_bar_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.oam-dma", 0xD019, oam_dma_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-on", 0x80AB, scene_on_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-stage-select", 0x8000, scene_off_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-menu", 0x8003, scene_menu_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-castle", 0x8006, scene_off_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-intro", 0x8009, scene_off_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-game-over", 0x800C, scene_off_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-ending", 0x800F, scene_off_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-get-weapon", 0x8012, scene_off_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-staff-roll", 0x8603, scene_off_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-credit-init", 0x8606, scene_off_hook) ||
        !nes_mod_register_function_entry_plugin("mm2.widescreen.scene-credit", 0x8609, scene_off_hook) ||
        !nes_mod_register_savestate_hook("mm2.widescreen.frame", save_frame, load_frame) ||
        !nes_mod_register_savestate_validator("mm2.widescreen.frame", validate_frame))
        fprintf(stderr, "[Widescreen] Failed to register the sprite hooks\n");
}

/* The page being built, read by the backports' tile allocator (src/mm2_bp_tiles.c): it keeps its CHR tile ids off every
 * part of the page, also the parts in the margins that have no OAM slot. */
int mm2_sprites_part_count(void) { return s_enabled ? s_b.count : 0; }
int mm2_sprites_part_tile(int part) { return s_enabled && part >= 0 && part < s_b.count ? s_b.parts[part].tile : -1; }
