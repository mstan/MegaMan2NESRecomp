/* mm2_ws_preview.c - "4:3 spawns": the objects beyond the original spawn window, drawn host side.
 *
 * The game's simulation is not touched in this mode (the hook sites that change it are off), so the guest's
 * RAM, CPU and hardware state are exactly the stock game's.  What the wide view shows beyond the native picture
 * is the terrain (the compositor) and the objects the game has created (their parts, from the sprite hooks, at
 * their true positions).  The objects it has NOT created yet - spawn-table entries (home/find_objects.asm; the
 * enemies at $B600/$B700/$B800/$B900 of the stage's bank, the items at $BA00/$BA40/$BA80/$BAC0) that lie beyond
 * the window the game uses - are previewed here:
 *
 *   isolated scope (cyc_mod_isolate_begin: a machine whose cycles clock nothing, restored at the end)
 *     bankswitch(stage); _generate_enemies / _generate_items for the entry   -> the game's own first state
 *     bankswitch($0A);   _draw_enemies_with_animation for that slot          -> the game's own sprite frame
 *   read the OAM it wrote, with the camera placed so the object is at X $80 (the OAM X is then exact)
 *
 * The camera is a poke into the scratch machine.  Nothing is written to the live machine and no guest cycle is
 * spent.  A preview animates (its frameset timers are kept here between frames) and is drawn under the real
 * sprites, never over the native picture; it is gone in the frame the game creates the real object (the entry is
 * then alive in a slot).
 */
#include "mm2_ws.h"
#include "mm2_coop.h"

#include <string.h>

Mm2Previews g_mm2_previews;
static uint64_t s_stat[4];

uint64_t mm2_preview_stat(int which) { return which >= 0 && which < 4 ? s_stat[which] : 0; }
void mm2_preview_clear(void) { g_mm2_previews.count = 0; }

enum {
    GUEST_BANKSWITCH = 0xC000,      /* home/bankswitch.asm: A = bank */
    GUEST_GEN_ENEMIES = 0xD753,     /* home/find_objects.asm: Y = table index */
    GUEST_GEN_ITEMS = 0xD7CC,
    GUEST_DRAW_OBJECT = 0xCDBF,     /* home/sprites.asm _draw_enemies_with_animation: X = $2B */
    SLOT = 0x1F,
    RAM_TIMER_LOWER = 0x0680,
    RAM_TIMER_UPPER = 0x06A0,
    OAM_BANK = 0x0A,
};

/* The frameset timers a preview has reached, so it animates in place between frames. */
typedef struct { uint16_t key; uint8_t lower, upper; uint32_t stamp; } Anim;
static Anim s_anim[96];
static uint32_t s_stamp;

static Anim *anim_find(uint16_t key) {
    Anim *oldest = &s_anim[0];
    for (size_t i = 0; i < sizeof s_anim / sizeof s_anim[0]; i++) {
        if (s_anim[i].stamp && s_anim[i].key == key) return &s_anim[i];
        if (s_anim[i].stamp < oldest->stamp) oldest = &s_anim[i];
    }
    memset(oldest, 0, sizeof *oldest);
    oldest->key = key;
    return oldest;
}

static int entry_pos(int stage, int kind, int idx) {
    if (idx < 0 || idx >= (kind ? 64 : 256)) return -1;
    int sc = mm2_world_bank_byte(stage, (uint16_t)((kind ? 0xBA00 : 0xB600) + idx));
    int x = mm2_world_bank_byte(stage, (uint16_t)((kind ? 0xBA40 : 0xB700) + idx));
    return sc == 0xFF ? -1 : sc * 256 + x;
}

static int call(uint16_t routine, int a, int y) {
    CycModRegs r;
    cyc_mod_regs(&r);
    r.a = (uint8_t)a;
    r.y = (uint8_t)y;
    return cyc_mod_call(routine, &r);
}

static void poke_camera(int cam) {
    cyc_mod_poke(RAM_zscreen_xcoord, (uint8_t)cam);
    cyc_mod_poke(RAM_zscreen_id, (uint8_t)(cam >> 8));
}

void mm2_preview_update(void) {
    Mm2Previews *pv = &g_mm2_previews;
    pv->count = 0;
    if (mm2_coop_enabled() || !g_mm2_enabled || g_mm2_spawns != MM2_SPAWN_CLASSIC || g_mm2_view_width <= 256 || mm2_scene_get() != MM2_SCENE_STAGE ||
        !mm2_world_ready() || RAM(RAM_zscroll_direction) != 0)
        return;
    int stage = RAM(RAM_zcurrent_stage) & 7, cam = camera16(), wl, wr;
    mm2_game_view(&wl, &wr);
    if (wl >= cam && wr <= cam + 255) return;       /* no margin: nothing to preview */
    pv->cam = cam;

    /* the entries the game has alive, and the candidates beyond its window */
    uint8_t alive_e[256], alive_i[64];
    memset(alive_e, 0, sizeof alive_e);
    memset(alive_i, 0, sizeof alive_i);
    for (int k = 0x10; k < 0x20; k++) {
        if (!(RAM(RAM_aobject_flag + k) & 0x80)) continue;
        int e = RAM(0x0100 + k - 0x10), it = RAM(0x0130 + k - 0x10);
        if (e != 0xFF) alive_e[e] = 1;
        if (it != 0xFF && it < 64) alive_i[it] = 1;
    }
    struct { int kind, idx, pos; } cand[96];
    int n = 0;
    for (int kind = 0; kind < 2; kind++) {
        for (int idx = 0;; idx++) {
            int p = entry_pos(stage, kind, idx);
            if (p < 0) break;
            if (kind ? alive_i[idx] : alive_e[idx]) continue;
            if (kind && RAM(0x0140 + idx) == 0) continue;          /* an item already taken does not respawn */
            if (!((p > cam + 255 && p <= wr + 24) || (p < cam && p >= wl - 24))) continue;
            if (n < 96) { cand[n].kind = kind; cand[n].idx = idx; cand[n].pos = p; n++; }
        }
    }
    if (!n) { memset(s_anim, 0, sizeof s_anim); return; }
    s_stamp++;

    if (!cyc_mod_isolate_begin()) { s_stat[2]++; return; }
    s_stat[0]++;
    for (int i = 0; i < n; i++) {
        int kind = cand[i].kind, idx = cand[i].idx, pos = cand[i].pos;
        /* a free slot: the highest one ($1F) is what _check_object picks */
        cyc_mod_poke(RAM_aobject_flag + SLOT, 0);
        cyc_mod_poke(0x0100 + SLOT - 0x10, 0xFF);
        cyc_mod_poke(0x0130 + SLOT - 0x10, 0xFF);
        if (!call(GUEST_BANKSWITCH, stage, 0)) { s_stat[2]++; break; }
        if (!call(kind ? GUEST_GEN_ITEMS : GUEST_GEN_ENEMIES, 0, idx)) { s_stat[2]++; break; }
        int tag = cyc_mod_peek(0x0100 + SLOT - 0x10), itag = cyc_mod_peek(0x0130 + SLOT - 0x10);
        if (!(cyc_mod_peek(RAM_aobject_flag + SLOT) & 0x80) || (kind ? itag != idx : tag != idx)) continue;
        Anim *an = anim_find((uint16_t)(kind << 8 | idx));
        cyc_mod_poke(RAM_TIMER_LOWER + SLOT, an->lower);
        cyc_mod_poke(RAM_TIMER_UPPER + SLOT, an->upper);
        cyc_mod_poke(0x2B, SLOT);
        cyc_mod_poke(0x06, 0);
        poke_camera(pos - 0x80);                                /* the object stands at X $80: OAM X is exact */
        if (!call(GUEST_BANKSWITCH, OAM_BANK, 0)) { s_stat[2]++; break; }
        if (!call(GUEST_DRAW_OBJECT, 0, 0)) { s_stat[2]++; break; }
        an->lower = cyc_mod_peek(RAM_TIMER_LOWER + SLOT);
        an->upper = cyc_mod_peek(RAM_TIMER_UPPER + SLOT);
        an->stamp = s_stamp;
        s_stat[1]++;
        int parts = cyc_mod_peek(0x06) / 4;
        for (int q = 0; q < parts && pv->count < MM2_MAX_PREVIEW_PARTS; q++) {
            int y = cyc_mod_peek(0x0200 + q * 4);
            if (y >= 0xEF) continue;
            Mm2Part *p = &pv->parts[pv->count++];
            p->source=0;p->root_x=p->root_y=0;
            p->y = (uint8_t)y;
            p->tile = cyc_mod_peek(0x0201 + q * 4);
            p->attr = cyc_mod_peek(0x0202 + q * 4);
            p->rel = (int16_t)(pos + (cyc_mod_peek(0x0203 + q * 4) - 0x80) - cam);
            p->key = (uint8_t)(i & 63);
            p->flags = 0;
            p->seat = 0;
        }
    }
    cyc_mod_isolate_end();
    for (size_t i = 0; i < sizeof s_anim / sizeof s_anim[0]; i++)   /* animations of previews no longer drawn go */
        if (s_anim[i].stamp && s_anim[i].stamp != s_stamp) memset(&s_anim[i], 0, sizeof s_anim[i]);
}
