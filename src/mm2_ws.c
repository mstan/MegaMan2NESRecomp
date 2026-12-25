/* mm2_ws.c - Mega Man 2's presentation: configuration, the compositor and the
 * game's additions to the cycle host (cyc_host_extras.h).  One compositor serves two features: the adaptive
 * widescreen (docs/WIDESCREEN.md) and No sprite flicker (docs/SPRITE_FLICKER.md), which also works at the stock
 * width (render_stock) and is what the widescreen draws its sprites with. */
#include "mm2_ws.h"
#include "mm2_proto.h"
#include "mm2_coop.h"
#include "mm2_coop_menu.h"
#include "mm2_net.h"

#include "cyc_host_extras.h"
#include "cyc_render.h"
#include "cyc_video.h"
#include "cyc_widescreen.h"
#include "cyc_interpolation.h"
#include "mod_function_hooks.h"
#include "mod_runtime.h"
#include "mod_savestate.h"
#ifdef CYC_WITH_SDL
#include "cyc_tcp.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void mm2_sprites_register(void);
void mm2_game_register(void);

const uint8_t *mm2_ram;
int          g_mm2_enabled;
int          g_mm2_hud_edges = 1;
int          g_mm2_pipi_entry = 1;
int          g_mm2_flicker_free;     /* the No sprite flicker feature (mm2_noflicker_set); off until a mod or option turns it on */
Mm2SpawnMode g_mm2_spawns = MM2_SPAWN_WIDENED;

static int s_noflicker_explicit;               /* --no-flicker / --widescreen-flicker was given: --widescreen no longer implies it */
static int s_aspect = NES_VIDEO_FIT;
static bool s_ready;
static uint8_t s_opaque[CYC_VIDEO_MAX_WIDTH * 240];
static uint32_t s_bg[256 * 240];
static FILE *s_log;
static int s_ext_left, s_ext_right, s_ext_valid;
static int s_nx0, s_nx0_valid, s_nx0_w;       /* the native picture's canvas column, slewed (see render) */
static int s_vt_hold, s_hud_left;             /* a vertical transition is under way: extents and columns are held */
static int s_interpolation_view=-1;

/* Capture only data here. The shared engine owns matching, interpolation,
 * buffers and publication, and never calls these cartridge helpers at present. */
int mm2_interpolation_background(int view,int canvas_x,int W,int cam,int painter,
    const uint32_t *pixels,const uint8_t *opaque,const uint32_t *palette) {
    const Mm2Frame *f=&g_mm2_frame;
    if(!cyc_interpolation_enabled() || !f->valid || f->stage_on!=MM2_SCENE_STAGE ||
       f->scroll_direction || f->native_arena || f->native_background || mm2_coop_menu_active())return -1;
    if(!mm2_world_ready() && !mm2_world_init())return -1;
    if(!mm2_coop_enabled())mm2_world_sync(f->stage,f->cam);
    int iv=cyc_interpolation_view(view,canvas_x,W,cam,painter!=0),stride;
    if(iv<0)return -1;
    uint8_t *op;uint32_t *bg=cyc_interpolation_background(iv,&op,&stride);
    uint32_t colors[16];for(int i=0;i<16;i++)colors[i]=palette?palette[i]:cyc_render_color(i);
    for(int y=0;y<240;y++)for(int x=-CYC_INTERPOLATION_MARGIN;x<W+CYC_INTERPOLATION_MARGIN;x++) {
        size_t to=(size_t)y*stride+x+CYC_INTERPOLATION_MARGIN;
        if(x>=0 && x<W) {bg[to]=pixels[y*W+x];op[to]=opaque?opaque[y*W+x]:0;continue;}
        int wx=cam+x;uint8_t tile,pal;int value=0;
        if(wx>=f->comp_left*256 && wx<(f->comp_right+1)*256 && mm2_world_shadow_tile(f->stage,wx,y,&tile,&pal)) {
            uint16_t a=(uint16_t)(cyc_render_line_bg_table(y)+tile*16+(y&7));int bit=7-(wx&7);
            value=((cyc_render_chr(a)>>bit)&1)|(((cyc_render_chr(a+8)>>bit)&1)<<1);
            bg[to]=colors[value?pal*4+value:0];
        } else bg[to]=0xFF000000u;
        op[to]=(uint8_t)(value!=0);
    }
    return iv;
}
void mm2_interpolation_part(int view,const Mm2Part *p,int x,const uint32_t pixels[64]) {
    uint64_t source=(p->flags&(MM2_PART_HUD|MM2_PART_FOREIGN))?0:p->source;
    cyc_interpolation_sprite(view,source,p->root_x,p->root_y,x,p->y+1,pixels,
        (p->attr&32)?CYC_INTERPOLATION_BEHIND:0);
}
enum { NX0_SLEW = 5 };
static uint64_t s_ext_clock, s_ext_gen;

/* what the last composed picture did, for the probes */
static struct {
    uint64_t vertical_frames, wide, pillar_scene, pillar_vertical, pillar_scroll, pillar_decode, pillar_other;
    int cam, view_left, native_x0, run_left, run_right, matched, compared;
    int sprite_parts;
    int last_reason;
} s_c;

/* the stock-width picture (render_stock): frames composed, frames left to the native picture, and the audit against it */
static struct {
    uint64_t composed, declined, audited, differ, differ_unexplained, reordered;
    int      last_diff, last_explained, last_reorder;
} s_stock;
static int s_audit;      /* compare every composed stock picture with the native one (probes: --noflicker-audit, or a --widescreen-log) */

enum { R_WIDE, R_DISABLED, R_NOFRAME, R_VERTICAL, R_BG_OFF, R_SCROLL_Y, R_SCROLL_X, R_RUN, R_DECODE, R_NOBG, R_ARENA };
static const char *const REASON[] = { "wide", "disabled", "no-frame", "vertical-transition", "bg-off", "scroll-y",
                                      "scroll-x", "run", "not-stage", "no-bg", "native-arena" };

/* ---- the compositor ---- */

enum { PLAYFIELD_LINE = 100 };

/* The screen and the row each visible line shows.  In a vertical transition the two
 * nametables hold the screen being left and the screen scrolled into, one above the
 * other: a line's nametable (the scroll's vertical bit) picks which. */
typedef struct { int16_t screen, row; } LineMap;
static LineMap s_lines[240];

static int vertical_scroll(void) {
    return cyc_render_line_scroll_y(0) != 0 || cyc_render_line_scroll_y(239) != 239;
}

/* One sprite part (8x8) at canvas column cx, as the PPU would draw it where it is visible: sprites enabled in
 * the line's mask (PPUMASK bit 4), the left 8 native columns clipped unless bit 2 (native_x0: the canvas column of
 * native column 0), the line's own sprite pattern table, flips, and behind-background where `behind` (W x H) is
 * set.  Parts are drawn from the top of the priority order down, and an opaque pixel takes its place even when
 * behind-background hides it: as on the PPU, a behind-background sprite still hides the sprites below it (the game
 * uses that: Wily 2's boss room hides the health bar behind such tiles on alternate pages).  The one drawing
 * routine of both widths.  Returns the pixels it painted. */
static uint8_t s_claim[CYC_VIDEO_MAX_WIDTH * 240];     /* pixels an opaque sprite pixel already took this picture */
static void claim_reset(int W, int H) { memset(s_claim, 0, (size_t)W * (size_t)H); }

static int draw_part(uint32_t *out, const uint8_t *behind, int W, int H, int cx, int native_x0, const Mm2Part *p) {
    int drawn = 0;
    uint32_t pixels[64]={0};
    for (int r = 0; r < 8; r++) {
        int py = p->y + 1 + r;
        if (py < 0 || py >= H || py >= 240) continue;
        if (W == 256 && (mm2_proto_composing() || mm2_coop_enabled()) && !g_mm2_flicker_free && p->slot < 64) {
            int selected = 0;
            for (int s = 0; s <= p->slot; s++) {
                int sy = g_mm2_frame.oam[s * 4] + 1;
                if (py >= sy && py < sy + 8) selected++;
            }
            if (selected > 8) continue;
        }
        uint8_t mask = cyc_render_line_mask(py);
        if (!(mask & 0x10)) continue;
        int row = (p->attr & 0x80) ? 7 - r : r;
        uint16_t pattern = (uint16_t)(cyc_render_line_sprite_table(py) + p->tile * 16);
        uint8_t lo = cyc_render_chr((uint16_t)(pattern + row)), hi = cyc_render_chr((uint16_t)(pattern + row + 8));
        for (int c = 0; c < 8; c++) {
            int px = cx + c;
            if (!(mask & 0x04) && px - native_x0 >= 0 && px - native_x0 < 8) continue;
            int bit = (p->attr & 0x40) ? c : 7 - c;
            int v = (p->flags & MM2_PART_CHARACTER) ? mm2_proto_tile_pixel(p->character_key,row,bit) :
                ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
            if (!v) continue;
            uint32_t color=mm2_coop_enabled() ? mm2_coop_color(p->seat,p->attr & 3,v,p->flags) :
                (p->flags & MM2_PART_CHARACTER_EFFECT) ? mm2_proto_effect_color(p->attr & 3, v) :
                (p->flags & MM2_PART_CHARACTER) ? mm2_proto_color(p->attr & 3, v) :
                cyc_render_color(16 + (p->attr & 3) * 4 + v);
            pixels[r*8+c]=color;
            if (px < 0 || px >= W) continue;
            size_t at = (size_t)py * (size_t)W + (size_t)px;
            if (s_claim[at]) continue;
            s_claim[at] = 1;
            if ((p->attr & 0x20) && behind && behind[at]) continue;
            out[at] = color;
            drawn++;
        }
    }
    if(s_interpolation_view>=0)mm2_interpolation_part(s_interpolation_view,p,cx,pixels);
    return drawn;
}

/* Whether the native OAM had a line with more than eight sprites (the PPU drops the rest there: the picture
 * legitimately differs from the composed one). */
static int native_line_overflow(const uint8_t *oam) {
    uint8_t line[256] = { 0 };
    for (int s = 0; s < 64; s++) {
        int y = oam[s * 4];
        if (y >= 0xEF) continue;
        for (int r = 0; r < 8; r++) {
            int l = y + 1 + r;
            if (l < 240 && ++line[l] > 8) return 1;
        }
    }
    return 0;
}

/* The audit of the stock-width picture (probes).  The composed picture legitimately differs from the native one
 * in two ways: the parts the page could not hold (the 64-slot cut, the eight a line), and the draw order (Mega Man
 * above the enemies instead of the page's parity).  So the check is of everything else: the same parts the game wrote,
 * drawn in the page's own order (its OAM slot order, which the PPU uses), must equal the native picture exactly,
 * unless the page was cut or a line had more than eight sprites.  differ counts frames where that picture is not
 * the native one, unexplained those without such a cause; last_diff is the latest frame's pixel count. */
static void stock_audit(const Mm2Frame *f, const uint32_t *composed, const uint32_t *native, const uint8_t *behind) {
    static uint32_t ref[256 * 240];
    const Mm2Part *by_slot[64] = { 0 };
    for (int i = 0; i < f->count; i++) {
        const Mm2Part *p = &f->parts[i];
        if (p->slot < 64 && (p->flags & (MM2_PART_EMITTED | MM2_PART_HUD | MM2_PART_FOREIGN))) by_slot[p->slot] = p;
    }
    if (!cyc_render_background(ref)) return;
    claim_reset(256, 240);
    for (int s = 0; s < 64; s++) {
        const Mm2Part *p = by_slot[s];
        if (!p || p->y >= 0xEF || p->rel < 0 || p->rel > 255) continue;
        draw_part(ref, behind, 256, 240, p->rel, 0, p);
    }
    int diff = 0, reordered = 0;
    for (int i = 0; i < 256 * 240; i++) {
        diff += ref[i] != native[i];
        reordered += ref[i] != composed[i];
    }
    int explained = native_line_overflow(f->oam) || mm2_sprites_page_cut();
    s_stock.audited++;
    s_stock.last_diff = diff;
    s_stock.last_explained = explained;
    s_stock.last_reorder = reordered;
    if (diff) {
        s_stock.differ++;
        if (!explained) s_stock.differ_unexplained++;
    }
    if (reordered) s_stock.reordered++;
}

/* The picture at the stock width with No sprite flicker: the PPU's exact background and every sprite part of the
 * frame (mm2_ws_sprites.c), from the page's own list plus the parts its 64 slots could not hold, each at the column
 * the console would put it (a part the game hides at a screen edge stays hidden), in the flicker-free priority order.
 * Anything that is not a stage's sprite page (title, menus, the stage select, cutscenes, the pause menu) keeps
 * the native picture: the compositor declines. */
static int render_stock(uint32_t *out, int W, int H, const uint32_t *native) {
    const Mm2Frame *f = &g_mm2_frame;
    if ((!g_mm2_flicker_free && !(mm2_proto_composing() || mm2_coop_enabled() || cyc_interpolation_enabled())) || !f->valid || f->stage_on != MM2_SCENE_STAGE || W != 256 || H != 240) {
        s_stock.declined++;
        return 0;
    }
    if(!cyc_render_background(out)) {
        if(mm2_coop_shared_fallback(out,W,H)) {s_stock.composed++;return 1;}
        s_stock.declined++;return 0;
    }
    const uint8_t *behind = cyc_frame_bg_opaque();
    s_interpolation_view=mm2_interpolation_background(0,0,W,f->cam,0,out,behind,NULL);
    claim_reset(W, H);
    for (int i = 0; i < f->count; i++) {       /* the first part is on top */
        const Mm2Part *p = &f->parts[i];
        if(mm2_coop_enabled() && (p->flags & MM2_PART_HUD))continue;
        if (p->y >= 0xEF || p->rel < 0 || p->rel > 255) continue;
        draw_part(out, behind, W, H, p->rel, 0, p);
    }
    s_stock.composed++;
    cyc_interpolation_overlay_begin(s_interpolation_view,out);
    mm2_coop_hud(out,W,H,-1);
    cyc_interpolation_overlay_end(s_interpolation_view,out);
    if (s_audit) stock_audit(f, out, native, behind);
    return 1;
}

static int render_frame(uint32_t *out, int W, int H, int native_x0, const uint32_t *native, void *user) {
    (void)user;
    (void)native_x0;
    if(mm2_coop_view(out,W,H))return 1;
    if(mm2_coop_enabled() && mm2_coop_view_mode()==1 && native && W>=2 && H==240) {
        /* Common title/intro/result frames have no per-seat world snapshot.
         * Keep the selected panel layout while both show that native scene. */
        int panels=mm2_coop_players();
        for(int y=0;y<H;y++)for(int x=0;x<W;x++) {
            int seat=x*panels/W,start=seat*W/panels,span=(seat+1)*W/panels-start;
            out[y*W+x]=native[y*256+(x-start)*256/span];
        }
        for(int seat=1;seat<panels;seat++)for(int y=0;y<H;y++)out[y*W+seat*W/panels]=0xFF000000u;
        cyc_render_set_margins(-1,-1);return 1;
    }
    if(mm2_coop_menu_active()&&mm2_coop_shared_fallback(out,W,H))return 1;
    int shared=mm2_coop_enabled() && !mm2_coop_view_mode();
    if (W <= 256 && !shared) return render_stock(out, W, H, native);
    const Mm2Frame *f = &g_mm2_frame;
    if ((f->native_arena || f->native_background) && H == 240 && native) {
        /* This scripted arena has no neighboring map. Keep its real sprites,
         * character replacement and flicker removal at native coordinates. */
        if (!render_stock(s_bg, 256, 240, native)) memcpy(s_bg, native, sizeof s_bg);
        for (int y = 0; y < 240; y++)
            memcpy(out + y * W + (W - 256) / 2, s_bg + y * 256, 256 * sizeof *out);
        cyc_render_set_native_origin((W - 256) / 2);
        s_c.last_reason = R_ARENA;
        s_c.native_x0 = (W - 256) / 2;
        s_c.pillar_scene++;
        return 1;
    }
    int reason = R_WIDE, vertical = 0;
    /* the pause menu over a stage: its window is drawn into the nametables, the stage is frozen, and the camera
     * the frame carries is the one the stage was paused at (mm2_ws_sprites.c) */
    int menu = f->stage_on == MM2_SCENE_MENU;
    if ((!g_mm2_enabled && !shared) || !mm2_world_ready()) reason = R_DISABLED;
    else if (!f->valid) reason = R_NOFRAME;
    else if (!(cyc_render_line_mask(PLAYFIELD_LINE) & 0x08)) reason = R_BG_OFF;
    else if (!menu && vertical_scroll()) {
        if (f->scroll_direction & 1) vertical = 1;
        else reason = R_SCROLL_Y;
    }
    int cam = f->cam, s_old = cam >> 8;
    /* the run, joined to the rooms its doors open into: the world is real on both sides of a door */
    int run_left = mm2_run_left(f->comp_left), run_right = mm2_run_right(f->comp_right);
    if (reason == R_WIDE && vertical && (cam & 255) != 0) reason = R_VERTICAL;   /* a vertical scroll never moves X */
    /* (the menu moves the scroll for its own drawing in a few rooms: Quick Man's beam rooms, the Wily boss rooms) */
    if (reason == R_WIDE && !menu && cyc_render_line_scroll_x(PLAYFIELD_LINE) != (cam & 511)) reason = R_SCROLL_X;
    /* a screen transition (a door) carries the camera past the run's end */
    if (reason == R_WIDE && (cam < run_left - 256 || cam + 256 > run_right + 256)) reason = R_RUN;
    if (cam < run_left) run_left = cam;
    if (cam + 256 > run_right) run_right = cam + 256;
    if (reason == R_WIDE && !cyc_render_background(s_bg)) {
        if(mm2_coop_shared_fallback(out,W,H))return 1;
        reason = R_NOBG;
    }
    for (int y = 0; y < 240; y++) {
        if (!vertical) { s_lines[y].screen = (int16_t)s_old; s_lines[y].row = (int16_t)y; continue; }
        int ny = cyc_render_line_scroll_y(y), n = ny / 240;
        s_lines[y].row = (int16_t)(ny % 240);
        s_lines[y].screen = (int16_t)(n == (s_old & 1) ? s_old : f->next_screen);
    }
    /* Whether this is a stage is the game's own state (the scene hooks of mm2_ws_sprites.c), never a
     * guess from the picture.  How well the map decodes to the nametables is kept as a diagnostic. */
    int matched = 0, compared = 0;
    if (reason == R_WIDE && !f->stage_on) reason = R_DECODE;
    if (reason == R_WIDE && !menu) {
        for (int y = 0; y < 240; y += 8) {
            int ny = vertical ? cyc_render_line_scroll_y(y) : y;
            if (vertical && (ny % 8)) continue;
            int r = (ny % 240) >> 3, ntsel = ny / 240;
            for (int c = 0; c < 32; c++) {
                int wx = cam + c * 8;
                uint8_t tile, pal;
                if (!mm2_world_tile_screen(f->stage, (wx >> 8) - (cam >> 8) + s_lines[y].screen, wx & 255, s_lines[y].row & ~7, &tile, &pal))
                    continue;
                uint16_t at = (uint16_t)(0x2000 + (vertical ? ntsel * 0x800 : 0) + ((wx >> 8) & 1) * 0x400 + r * 32 +
                                         ((wx >> 3) & 31));
                compared++;
                if (cyc_render_nametable(at) == tile) matched++;
            }
        }
    }
    s_c.matched = matched;
    s_c.compared = compared;
    s_c.last_reason = reason;
    if (reason != R_WIDE) {
        if (reason == R_VERTICAL) s_c.pillar_vertical++;
        else if (reason == R_DECODE) s_c.pillar_decode++;
        else if (reason == R_SCROLL_X || reason == R_SCROLL_Y) s_c.pillar_scroll++;
        else s_c.pillar_scene++;
        if (H == 240 && (mm2_proto_composing() || mm2_coop_enabled()) && render_stock(s_bg, 256, 240, native)) {
            for (size_t p = 0; p < (size_t)W * (size_t)H; p++) out[p] = 0xFF000000u;
            for (int y = 0; y < 240; y++)
                memcpy(out + y * W + (W - 256) / 2, s_bg + y * 256, 256 * sizeof *out);
            return 1;
        }
        return 0;
    }
    s_c.vertical_frames += vertical;

    /* The extents the view anchors to.  A run that GROWS (a shaft opening onto a wide room, a door into a longer
     * chain) is taken at a few pixels per frame, so terrain is revealed by a wipe rather than appearing at once;
     * one that SHRINKS (a fall into a shaft or a boss room: nothing is beside the new room) is taken at once, so
     * no terrain that is not beside the room is ever drawn.  A checkpoint load or a new stage takes the extents
     * at once.
     *
     * A vertical transition never moves the picture sideways: from its second frame the native
     * picture's column and the bars' column stay what they were when it began.  (The camera's screen id changes
     * halfway through the scroll, the run's table index only at its end: following them moved the picture across
     * by a screen's worth of extents and back, a fall from one shaft into the next swung it 85 pixels.) */
    int vtrans = (f->scroll_direction & 1) != 0;       /* from the first frame the game starts the transition to its last */
    int hold = vtrans && s_vt_hold;
    s_vt_hold = vtrans;
    int nx0, hud_left;
    if (hold) {
        /* (the terrain limits stay the room the camera is in: the true extents, never the held ones) */
        nx0 = s_nx0;
        hud_left = s_hud_left;
    } else {
        uint64_t clock = mm2_sprites_stat(3);
        int snap = !s_ext_valid || s_ext_gen != mm2_world_generation() || clock < s_ext_clock || clock - s_ext_clock > 600;
        if (snap) {
            s_ext_left = run_left;
            s_ext_right = run_right;
        } else {
            int step = (int)(clock - s_ext_clock) * 8 + 8;
            s_ext_left = run_left < s_ext_left ? (s_ext_left - run_left < step ? run_left : s_ext_left - step) : run_left;
            s_ext_right = run_right > s_ext_right ? (run_right - s_ext_right < step ? run_right : s_ext_right + step) : run_right;
        }
        s_ext_valid = 1;
        s_ext_gen = mm2_world_generation();
        s_ext_clock = clock;
        if (s_ext_left > cam) s_ext_left = cam;
        if (s_ext_right < cam + 256) s_ext_right = cam + 256;
        run_left = s_ext_left;
        run_right = s_ext_right;
        mm2_view_left(cam, W, run_left, run_right, &nx0);
        /* The native picture's column follows its target at no more than NX0_SLEW pixels a frame: a room whose
         * surroundings differ (a fall from a wide room into a shaft) moves the picture across instead of jumping.
         * Ordinary scrolling moves the target by the camera's own speed (at most 4), well inside the limit. */
        if (snap || !s_nx0_valid || s_nx0_w != W) {
            s_nx0 = nx0;
        } else {
            int d = nx0 - s_nx0;
            s_nx0 += d > NX0_SLEW ? NX0_SLEW : d < -NX0_SLEW ? -NX0_SLEW : d;
        }
        nx0 = s_nx0;
        /* the bars sit at the left edge of the map the canvas shows (a shaft or a boss room is centered with
         * black around it) */
        hud_left = run_left - (cam - nx0) > 0 ? run_left - (cam - nx0) : 0;
        s_hud_left = hud_left;
    }
    s_nx0_valid = 1;
    s_nx0_w = W;
    int vl = cam - nx0;
    if(!vertical && !menu && mm2_coop_enabled() && !mm2_coop_view_mode()) {
        vl=mm2_coop_shared_left(vl,W,run_left,run_right);nx0=cam-vl;
    }
    s_c.cam = cam;
    s_c.view_left = vl;
    s_c.native_x0 = nx0;
    s_c.run_left = run_left;
    s_c.run_right = run_right;
    cyc_render_set_native_origin(nx0);
    if (!vertical && !menu && !mm2_coop_enabled()) mm2_world_sync(f->stage, cam);     /* the menu's window must not be remembered as terrain */

    uint32_t colors[4][4];
    uint32_t backdrop = cyc_render_color(0);
    for (int p = 0; p < 4; p++) for (int c = 0; c < 4; c++) colors[p][c] = c ? cyc_render_color(p * 4 + c) : backdrop;
    uint16_t pattern = cyc_render_line_bg_table(PLAYFIELD_LINE);
    const uint8_t *bg_opaque = cyc_frame_bg_opaque();

    for (int y = 0; y < H; y++) {
        uint32_t *row = &out[y * W];
        uint8_t *op = &s_opaque[y * W];
        int sl = y < 240 ? s_lines[y].screen : s_old, wy = y < 240 ? s_lines[y].row : y;
        /* the run the line's screen belongs to */
        int rs = sl == s_old ? f->comp_left : f->next_comp_left, re = sl == s_old ? f->comp_right : f->next_comp_right;
        for (int x = 0; x < W;) {
            int wx = vl + x;
            if (wx >= cam && wx < cam + 256) {
                row[x] = s_bg[y * 256 + (wx - cam)];
                op[x] = bg_opaque[y * 256 + (wx - cam)];
                x++;
                continue;
            }
            uint8_t tile = 0, pal = 0;
            int ok = 0;
            if (y < 240 && wx >= 0) {
                if (vertical) {
                    int t = sl + (wx >> 8) - (cam >> 8);
                    ok = t >= rs && t <= re && mm2_world_tile_screen(f->stage, t, wx & 255, wy, &tile, &pal);
                } else {
                    ok = wx >= run_left && wx < run_right && mm2_world_shadow_tile(f->stage, wx, wy, &tile, &pal);
                }
            }
            if (!ok) { op[x] = 0; x++; continue; }
            uint8_t lo = cyc_render_chr((uint16_t)(pattern + tile * 16 + (wy & 7)));
            uint8_t hi = cyc_render_chr((uint16_t)(pattern + tile * 16 + (wy & 7) + 8));
            int end = x + (8 - (wx & 7));
            if (end > W) end = W;
            /* stop at the native window's edge so its pixels stay exact */
            if (wx < cam && wx + (end - x) > cam) end = x + (cam - wx);
            for (; x < end; x++, wx++) {
                int shift = 7 - (wx & 7), px = ((lo >> shift) & 1) | (((hi >> shift) & 1) << 1);
                row[x] = colors[pal][px];
                op[x] = px != 0;
            }
        }
    }

    s_interpolation_view=mm2_interpolation_background(0,0,W,vl,0,out,s_opaque,NULL);
    int drawn = 0;
    claim_reset(W, H);
    /* sprites: priority order, the first on top */
    for (int i = 0; i < f->count; i++) {
        const Mm2Part *p = &f->parts[i];
        if(mm2_coop_enabled() && (p->flags & MM2_PART_HUD))continue;
        if (p->y >= 0xEF) continue;
        int cx;
        if (p->flags & MM2_PART_HUD) cx = g_mm2_hud_edges ? hud_left + p->rel : nx0 + p->rel;
        else cx = nx0 + p->rel;
        if (cx <= -8-CYC_INTERPOLATION_MARGIN || cx >= W+CYC_INTERPOLATION_MARGIN) continue;
        drawn += draw_part(out, s_opaque, W, H, cx, nx0, p) != 0;
    }
    /* previews of what the original window has not created yet (4:3 spawns): drawn after the real sprites (they take only the pixels those left), and never
     * over the native picture, which stays exactly what the game drew */
    {
        const Mm2Previews *pv = &g_mm2_previews;
        for (int i = 0; i < pv->count; i++) {
            const Mm2Part *p = &pv->parts[i];
            if (p->y >= 0xEF) continue;
            int cx = nx0 + p->rel + (pv->cam - f->cam);
            if (cx <= -8 || cx >= W || (cx + 8 > nx0 && cx < nx0 + 256)) continue;
            drawn += draw_part(out, s_opaque, W, H, cx, nx0, p) != 0;
        }
    }
    s_c.sprite_parts = drawn;
    cyc_interpolation_overlay_begin(s_interpolation_view,out);
    mm2_coop_hud(out,W,H,-1);
    cyc_interpolation_overlay_end(s_interpolation_view,out);
    s_c.wide++;
    return 1;
}

/* ---- configuration ---- */
static int render(uint32_t *out,int W,int H,int native_x0,const uint32_t *native,void *user) {
    s_interpolation_view=-1;
    cyc_interpolation_scene((uint64_t)g_mm2_frame.stage | ((uint64_t)g_mm2_frame.comp_left<<8) |
        ((uint64_t)g_mm2_frame.comp_right<<16) | ((uint64_t)mm2_coop_view_mode()<<24) |
        ((uint64_t)mm2_world_generation()<<32));
    int handled=render_frame(out,W,H,native_x0,native,user);
    if(mm2_coop_enabled() || !mm2_proto_character() || !g_mm2_frame.valid ||
       g_mm2_frame.stage_on!=MM2_SCENE_MENU || mm2_scene_get()!=MM2_SCENE_MENU ||
       RAM(0xFE)!=1 || !native || W<256 || H!=240)return handled;
    int origin=handled?s_c.native_x0:native_x0;
    if(!handled) {
        for(int i=0;i<W*H;i++)out[i]=0xFF000000u;
        for(int y=0;y<H;y++)memcpy(out+y*W+origin,native+y*256,256*sizeof *out);
        cyc_render_set_native_origin(origin);
    }
    int x=origin+152,y=161;
    if(x>0 && x+16<=W)mm2_char_life_icon(mm2_proto_character(),out,W,H,x,y,out[y*W+x-1]);
    return 1;
}

/* The compositor, the background capture and the sprite list are on for either feature: the widescreen (any
 * width) or No sprite flicker (the stock width included).  With neither the machine's own picture is presented. */
int mm2_ws_composing(void) { return g_mm2_enabled || g_mm2_flicker_free || cyc_interpolation_enabled() || (mm2_proto_composing() || mm2_coop_enabled()); }

static void apply(void) {
    if (!s_ready) return;
    int compose = mm2_ws_composing();
    if (compose) {
        cyc_render_capture_background(true);
        cyc_render_set_compositor(render, NULL);
        cyc_render_set_stock_compositing(true);
    } else {
        cyc_render_set_compositor(NULL, NULL);
        cyc_render_set_stock_compositing(false);
        cyc_render_capture_background(false);
    }
    cyc_video_set_mode(g_mm2_enabled ? s_aspect : NES_VIDEO_STOCK);
    mm2_sprites_configure(compose);
    mm2_game_configure(g_mm2_enabled);
}

/* The No sprite flicker feature (mods/noflicker_plugin.c, --no-flicker). */
void mm2_ws_refresh(void) { apply(); }

void mm2_noflicker_set(int enabled) {
    if(mm2_net_locked())return;
    g_mm2_flicker_free = enabled != 0;
    apply();
}

void mm2_ws_set_mod_enabled(int enabled) {
    if(mm2_net_locked())return;
    g_mm2_enabled = enabled != 0;
    if (!g_mm2_enabled) {
        s_aspect = NES_VIDEO_FIT;
        g_mm2_hud_edges = 1;
        g_mm2_pipi_entry = 1;
        g_mm2_spawns = MM2_SPAWN_WIDENED;
    }
    apply();
}

void mm2_ws_configure(const char *aspect, const char *spawns, const char *hud) {
    if(mm2_net_locked())return;
    int value;
    if (aspect && nes_video_geometry_parse(aspect, &value) && value != NES_VIDEO_STOCK) s_aspect = value;
    g_mm2_spawns = spawns && !strcmp(spawns, "classic") ? MM2_SPAWN_CLASSIC : MM2_SPAWN_WIDENED;
    g_mm2_hud_edges = !hud || strcmp(hud, "center") != 0;
    /* This only affects solo play. Keep the local preference across netplay. */
    char pipi[16];
    g_mm2_pipi_entry = !nes_mod_option_value(CYC_WIDESCREEN_PACKAGE, CYC_WIDESCREEN_FEATURE,
                                             "pipi-spawn", pipi, sizeof pipi) || strcmp(pipi, "false") != 0;
    apply();
}

/* ---- the game's additions to the host ---- */

static void log_frame(void);

/* --widescreen-census FILE: how many frames each enemy/item type was alive (slots $10-$1F), written at exit,
 * for stock and mod-on runs alike (tools/ws_census_check.py compares them: a hook that culls or never
 * lets a type live shows as a type that is alive in stock and not with the mod). */
static FILE *s_census;
static char s_census_path[512];
static uint64_t s_census_frames, s_census_alive[256], s_census_spawned[256];
static uint8_t s_census_prev[32];
static int s_census_ev[400][3], s_census_ev_n;

static void census_write(void) {
    if (!s_census_path[0]) return;
    FILE *f = fopen(s_census_path, "w");
    if (!f) return;
    fprintf(f, "{\"frames\":%llu,\"alive\":{", (unsigned long long)s_census_frames);
    int first = 1;
    for (int t = 0; t < 256; t++) {
        if (!s_census_alive[t]) continue;
        fprintf(f, "%s\"%d\":[%llu,%llu]", first ? "" : ",", t, (unsigned long long)s_census_alive[t],
                (unsigned long long)s_census_spawned[t]);
        first = 0;
    }
    fputs("},\"spawns\":[", f);
    for (int i = 0; i < s_census_ev_n; i++)
        fprintf(f, "%s[%d,%d,%d]", i ? "," : "", s_census_ev[i][0], s_census_ev[i][1], s_census_ev[i][2]);
    fputs("]}\n", f);
    fclose(f);
}

static void census_frame(void) {
    if (!s_census_path[0] || !mm2_ram) return;
    s_census_frames++;
    for (int k = 0x10; k < 0x20; k++) {
        int alive = (RAM(RAM_aobject_flag + k) & 0x80) != 0, t = RAM(RAM_aobject_pointer + k) & 0xFF;
        if (!alive) { s_census_prev[k] = 0; continue; }
        s_census_alive[t]++;
        if (!s_census_prev[k]) {
            s_census_spawned[t]++;
            if (s_census_ev_n < 400) { s_census_ev[s_census_ev_n][0] = (int)s_census_frames; s_census_ev[s_census_ev_n][1] = t; s_census_ev[s_census_ev_n][2] = (RAM(RAM_aobject_screen + k) << 8 | RAM(RAM_aobject_xcoord + k)) - camera16(); s_census_ev_n++; }
        }
        s_census_prev[k] = 1;
    }
}

static void x_power_on(void *ctx) {
    (void)ctx;
    mm2_ram = cyc_cpu_ram();
    mm2_world_init();
    mm2_world_reset();
    mm2_sprites_reset();
    mm2_game_reset();
    memset(&s_c, 0, sizeof s_c);
    memset(&s_stock, 0, sizeof s_stock);
    s_ready = true;
    apply();
}

static void x_frame_begin(void *ctx) {
    (void)ctx;
    if(mm2_ws_composing()!=cyc_render_stock_compositing())apply();
    mm2_game_frame_begin(mm2_net_sealed()?mm2_coop_simulation_width():(g_mm2_enabled ? cyc_video_width() : 256));
}

static void dump_parts(void) {
    static FILE *f; static int init;
    if (!init) { init = 1; const char *p = getenv("MM2_WS_PARTS"); if (p) f = fopen(p, "w"); }
    if (!f) return;
    static long n;
    fprintf(f, "F%ld valid=%d count=%d:", n++, g_mm2_frame.valid, g_mm2_frame.count);
    for (int i = 0; i < g_mm2_frame.count; i++) { const Mm2Part *p = &g_mm2_frame.parts[i]; fprintf(f, " [%d,%02X,%02X,%02X,k%d,f%d]", p->rel, p->y, p->tile, p->attr, p->key, p->flags); }
    fprintf(f, "\n inv=%02X st=%02X OAM:", mm2_ram[0x4B], mm2_ram[0x2C]);
    for (int s = 0; s < 64; s++) { const uint8_t *o = g_mm2_frame.oam + s * 4; if (o[0] < 0xEF) fprintf(f, " %d:%02X/%02X/%02X/%02X", s, o[0], o[1], o[2], o[3]); }
    fprintf(f, "\n");
}

static void x_frame_end(void *ctx) {
    (void)ctx;
    if(mm2_coop_enabled() && g_mm2_frame.valid && g_mm2_frame.stage_on==MM2_SCENE_STAGE &&
       !mm2_coop_menu_active() && !(g_mm2_frame.scroll_direction&1))
        mm2_world_sync(mm2_coop_world_stage(),mm2_coop_native_camera());
    dump_parts();
    if (g_mm2_enabled) mm2_game_frame_end();
    census_frame();
    if (s_log) {
        int w, h;
        cyc_render_present(&w, &h);
        log_frame();
    }
}

static void x_state_loaded(void *ctx) {
    (void)ctx;
    if(mm2_coop_enabled())mm2_world_invalidate_presentation();else mm2_world_reset();
}

static const CycHostOption OPTIONS[] = {
    { "--widescreen", true, "fit | 16:9 | 21:9 | 32:9 | off: enable the widescreen mod at that aspect (overrides Mods)" },
    { "--widescreen-spawns", true, "widened | classic: spawn across the wide view, or at the original 4:3 timing" },
    { "--widescreen-hud", true, "edges | center: health bars at the screen edge or beside the playfield" },
    { "--no-flicker", true, "on | off: No sprite flicker, every sprite part of a stage frame in a fixed priority at any width (overrides Mods; --widescreen implies on unless given)" },
    { "--widescreen-flicker", true, "free | original: the same as --no-flicker on | off" },
    { "--noflicker-audit", false, "compare each stock-width composed picture with the native one (the log's noflicker counters; probes)" },
    { "--widescreen-log", true, "FILE: one JSON line per frame (the mod's state; probes)" },
    { "--widescreen-census", true, "FILE: alive/spawned frames per enemy type at exit (works with the mod off: the stock baseline)" },
};

static bool x_option(void *ctx, const char *name, const char *value) {
    (void)ctx;
    if (!strcmp(name, "--widescreen-spawns")) {
        if (strcmp(value, "widened") && strcmp(value, "classic")) return false;
        g_mm2_spawns = strcmp(value, "classic") ? MM2_SPAWN_WIDENED : MM2_SPAWN_CLASSIC;
        return true;
    }
    if (!strcmp(name, "--widescreen-hud")) {
        if (strcmp(value, "edges") && strcmp(value, "center")) return false;
        g_mm2_hud_edges = !strcmp(value, "edges");
        return true;
    }
    if (!strcmp(name, "--no-flicker") || !strcmp(name, "--widescreen-flicker")) {
        int on = !strcmp(value, "on") || !strcmp(value, "free");
        if (!on && strcmp(value, "off") && strcmp(value, "original")) return false;
        s_noflicker_explicit = 1;
        mm2_noflicker_set(on);
        return true;
    }
    if (!strcmp(name, "--noflicker-audit")) {
        s_audit = 1;
        return true;
    }
    if (!strcmp(name, "--widescreen")) {
        int aspect;
        if (!strcmp(value, "off")) { mm2_ws_set_mod_enabled(0); return true; }
        if (!nes_video_geometry_parse(value, &aspect) || aspect == NES_VIDEO_STOCK) return false;
        s_aspect = aspect;
        g_mm2_enabled = 1;
        if (!s_noflicker_explicit) g_mm2_flicker_free = 1;     /* the widescreen's sprites were flicker-free by default */
        apply();
        return true;
    }
    if (!strcmp(name, "--widescreen-census")) {
        snprintf(s_census_path, sizeof s_census_path, "%s", value);
        atexit(census_write);
        return true;
    }
    if (!strcmp(name, "--widescreen-log")) {
        s_log = fopen(value, "w");
        s_audit = s_log != NULL;
        return s_log != NULL;
    }
    return false;
}

static int state_json(char *buf, int cap) {
    const Mm2Frame *f = &g_mm2_frame;
    int n = snprintf(buf, (size_t)cap,
                     "\"enabled\":%d,\"compositor\":%d,\"render_width\":%d,\"sim_width\":%d,\"camera\":%d,\"run\":[%d,%d],"
                     "\"stage\":%d,\"reason\":\"%s\",\"matched\":%d,\"compared\":%d,\"view_left\":%d,\"native_x0\":%d,"
                     "\"wide_frames\":%llu,\"pillar\":{\"scene\":%llu,\"vertical\":%llu,\"scroll\":%llu,\"decode\":%llu},"
                     "\"vertical_frames\":%llu,\"stage_on\":%d,\"comp\":[%d,%d],\"parts\":%d,\"drawn\":%d,\"phantoms\":%llu,\"latches\":%llu,\"spawns\":%d,\"hud_edges\":%d,\"frame_valid\":%d,"
                     "\"scroll_direction\":%d,",
                     g_mm2_enabled, cyc_render_has_compositor(), cyc_video_width(), g_mm2_view_width, camera16(), RAM(RAM_zstart_scrolling_mapset),
                     RAM(RAM_zend_scrolling_mapset), RAM(RAM_zcurrent_stage), REASON[s_c.last_reason], s_c.matched,
                     s_c.compared, s_c.view_left, s_c.native_x0, (unsigned long long)s_c.wide,
                     (unsigned long long)s_c.pillar_scene, (unsigned long long)s_c.pillar_vertical,
                     (unsigned long long)s_c.pillar_scroll, (unsigned long long)s_c.pillar_decode,
                     (unsigned long long)s_c.vertical_frames, f->stage_on, f->comp_left, f->comp_right, f->count, s_c.sprite_parts, (unsigned long long)mm2_sprites_stat(1), (unsigned long long)mm2_sprites_stat(3),
                     (int)g_mm2_spawns, g_mm2_hud_edges, f->valid, RAM(RAM_zscroll_direction));
    {
        int e, tt, m;
        mm2_sprites_pose(&e, &tt, &m);
        n += snprintf(buf + n, (size_t)(cap - n), "\"mm\":{\"emit\":%d,\"total\":%d,\"mism\":%d,\"status\":%d},", e, tt, m, RAM(0x2C));
        n += snprintf(buf + n, (size_t)(cap - n),
                      "\"noflicker\":{\"on\":%d,\"composing\":%d,\"stock\":{\"composed\":%llu,\"declined\":%llu,\"audited\":%llu,\"differ\":%llu,\"unexplained\":%llu,\"reordered\":%llu,\"last_diff\":%d,\"last_explained\":%d,\"last_reorder\":%d}},",
                      g_mm2_flicker_free, mm2_ws_composing(), (unsigned long long)s_stock.composed, (unsigned long long)s_stock.declined,
                      (unsigned long long)s_stock.audited, (unsigned long long)s_stock.differ, (unsigned long long)s_stock.differ_unexplained,
                      (unsigned long long)s_stock.reordered, s_stock.last_diff, s_stock.last_explained, s_stock.last_reorder);
        n += snprintf(buf + n, (size_t)(cap - n), "\"flicker\":{\"free\":%d,\"oam_full\":%llu,\"extra_obj\":%llu,\"extra_parts\":%llu,\"extra_bar\":%llu,\"fail\":%llu},",
                      g_mm2_flicker_free, (unsigned long long)mm2_sprites_stat(6), (unsigned long long)mm2_sprites_stat(7),
                      (unsigned long long)mm2_sprites_stat(8), (unsigned long long)mm2_sprites_stat(9), (unsigned long long)mm2_sprites_stat(10));
    }
    n += mm2_game_json(buf + n, cap - n);
    return n;
}

static long s_log_frame;
static void log_frame(void) {
    static char buf[4096];
    int n = snprintf(buf, sizeof buf, "{\"frame\":%ld,", s_log_frame++);
    n += state_json(buf + n, (int)sizeof buf - n);
    fprintf(s_log, "%.*s}\n", n, buf);
}

#ifdef CYC_WITH_SDL
static void tcp_state(int id, const char *line) {
    (void)line;
    char f[2400];
    state_json(f, (int)sizeof f);
    cyc_tcp_ok(id, f);
}

/* Test fixture: write CPU RAM (never a player feature). */
static void tcp_poke(int id, const char *line) {
    if(mm2_net_locked()){cyc_tcp_err(id,"session profile is sealed");return;}
    long addr = -1, value = -1;
    if (!cyc_tcp_long(line, "addr", &addr) || !cyc_tcp_long(line, "value", &value) || value < 0 || value > 255 ||
        !cyc_mod_poke((uint16_t)addr, (uint8_t)value)) {
        cyc_tcp_err(id, "mm2_ws_poke: addr (RAM), value 0-255");
        return;
    }
    cyc_tcp_ok(id, NULL);
}

static void x_tcp_setup(void *ctx) {
    (void)ctx;
    cyc_tcp_register("mm2_ws_state", "widescreen: mode, camera, run, compositor state", tcp_state);
    cyc_tcp_register("mm2_ws_poke", "test fixture: write RAM (addr, value)", tcp_poke);
}
#endif

static const CycHostExtras EXTRAS = {
    .ctx = NULL,
    .power_on = x_power_on,
    .frame_begin = x_frame_begin,
    .frame_end = x_frame_end,
    .options = OPTIONS,
    .option_count = sizeof OPTIONS / sizeof OPTIONS[0],
    .option = x_option,
    .state_loaded = x_state_loaded,
#ifdef CYC_WITH_SDL
    .tcp_setup = x_tcp_setup,
#endif
};

/* Compose this frame's wide picture now (the host otherwise does it at present, after every frame_end): another mod
 * that rewrites CHR RAM at its frame_end must not change the tiles under the frame just drawn. */
void mm2_ws_precompose(void) {
    int w, h;
    if (mm2_ws_composing()) cyc_render_present(&w, &h);
}

/* composed with the other mods' fragments into the game's single cyc_host_extras() (src/mm2_host.c) */
const CycHostExtras *mm2_ws_extras(void) { return &EXTRAS; }

void mm2_ws_register(void) {
    mm2_world_register_state();
    mm2_sprites_register();
    mm2_game_register();
}
