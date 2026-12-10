/*
 * mm2_host.c - the game's single cyc_host_extras(): the merge of every mod's
 * host callbacks (the cycle host takes one CycHostExtras per program).
 *
 * Each mod exposes its callbacks as a CycHostExtras fragment.  Only the
 * fields the mods use are merged: power_on, frame_begin, frame_end, option,
 * tcp_setup, audio_mix, state_loaded, input, event.  Fragments run in the
 * order listed; audio_mix passes the same buffer through each in turn.
 */
#include "cyc_host_extras.h"
#include "mm2_proto.h"
#include "mm2_weapons.h"
#include "mm2_coop.h"
#include "mm2_net.h"
#include "mm2_coop_menu.h"
#include "cyc_interpolation.h"
#include "cyc_render.h"

#include <stdlib.h>
#include <string.h>

const CycHostExtras *mm2_bp_extras(void);
const CycHostExtras *mm2_slowdown_extras(void);
void mm2_bp_register(void);
#ifdef MM2_HAS_WIDESCREEN
const CycHostExtras *mm2_ws_extras(void);
void mm2_ws_precompose(void);
int mm2_bp_tiles_pending(void);
#endif

static const CycHostExtras *s_part[] = {
#ifdef MM2_HAS_WIDESCREEN
    NULL,   /* filled by init(): mm2_ws_extras() */
#endif
    NULL,   /* mm2_bp_extras() */
    NULL,   /* mm2_slowdown_extras() */
    NULL,   /* mm2_proto_extras() */
    NULL,   /* mm2_weapons_extras() */
    NULL,   /* mm2_coop_extras() */
    NULL,   /* mm2_coop_menu_extras(): route either seat's Start after the anchor */
};
static int s_parts;
static CycHostExtras s_merged;
static CycHostOption s_options[64];
static size_t s_option_count;
static int s_ready;

#define EACH(call) for (int i = 0; i < s_parts; i++) { call; }

static void m_power_on(void *ctx) { (void)ctx; EACH(if (s_part[i]->power_on) s_part[i]->power_on(s_part[i]->ctx)) }
static void m_frame_begin(void *ctx) { (void)ctx;cyc_interpolation_frame_begin(); EACH(if (s_part[i]->frame_begin) s_part[i]->frame_begin(s_part[i]->ctx)) }
static void m_frame_end(void *ctx) {
    (void)ctx;
#ifdef MM2_HAS_WIDESCREEN
    /* the backports rewrite CHR RAM tiles at their frame_end: the wide picture of THIS frame is composed first */
    if (mm2_bp_tiles_pending()) mm2_ws_precompose();
#endif
    EACH(if (s_part[i]->frame_end) s_part[i]->frame_end(s_part[i]->ctx))
    if(cyc_interpolation_enabled()) {
        int w,h;const uint32_t *pixels=cyc_render_present(&w,&h);
        cyc_interpolation_complete(pixels,w,h);
    }
}
static void m_state_loaded(void *ctx) {
    (void)ctx;cyc_interpolation_reset();cyc_interpolation_frame_begin();
    EACH(if (s_part[i]->state_loaded) s_part[i]->state_loaded(s_part[i]->ctx))
    if(cyc_interpolation_enabled()) {int w,h;const uint32_t *p=cyc_render_present(&w,&h);cyc_interpolation_complete(p,w,h);}
}
static void m_tcp_setup(void *ctx) { (void)ctx; EACH(if (s_part[i]->tcp_setup) s_part[i]->tcp_setup(s_part[i]->ctx)) }
static void m_audio_mix(void *ctx, int16_t *s, size_t n) { (void)ctx; EACH(if (s_part[i]->audio_mix) s_part[i]->audio_mix(s_part[i]->ctx, s, n)) }
static void m_input(void *ctx, uint8_t b[2]) { (void)ctx; EACH(if (s_part[i]->input) s_part[i]->input(s_part[i]->ctx, b)) }
static void m_event(void *ctx, const void *e, int p) { (void)ctx; EACH(if (s_part[i]->event) s_part[i]->event(s_part[i]->ctx, e, p)) }

static bool m_option(void *ctx, const char *name, const char *value) {
    (void)ctx;mm2_net_note_option(name);
    for (int i = 0; i < s_parts; i++) {
        const CycHostExtras *x = s_part[i];
        if (!x->option) continue;
        for (size_t k = 0; k < x->option_count; k++)
            if (!strcmp(x->options[k].name, name)) return x->option(x->ctx, name, value);
    }
    return false;
}

static void init(void) {
    if (s_ready) return;
    s_ready = 1;
    int n = 0;
#ifdef MM2_HAS_WIDESCREEN
    s_part[n++] = mm2_ws_extras();
#endif
    s_part[n++] = mm2_bp_extras();
    s_part[n++] = mm2_slowdown_extras();
    s_part[n++] = mm2_proto_extras();
    s_part[n++] = mm2_weapons_extras();
    s_part[n++] = mm2_coop_extras();
    s_part[n++] = mm2_coop_menu_extras();
    s_parts = n;
    for (int i = 0; i < s_parts; i++) {
        const CycHostExtras *x = s_part[i];
        if (x->input_profile && !s_merged.input_profile) s_merged.input_profile = x->input_profile;
        /* Display fields (present, view modes, menu rows, settings) belong to
         * exactly one fragment, the first that sets them. */
        if (x->present && !s_merged.present) { s_merged.present = x->present; s_merged.ctx = x->ctx; }
        if (x->view_modes && !s_merged.view_modes) {
            s_merged.view_modes = x->view_modes;
            s_merged.get_view_mode = x->get_view_mode;
            s_merged.set_view_mode = x->set_view_mode;
        }
        if (x->menu_items && !s_merged.menu_items) {
            s_merged.menu_items = x->menu_items;
            s_merged.menu_item_count = x->menu_item_count;
            s_merged.menu_callbacks = x->menu_callbacks;
        }
        if (x->load_setting && !s_merged.load_setting) {
            s_merged.load_setting = x->load_setting;
            s_merged.save_settings = x->save_settings;
        }
        if (x->audio_rate && !s_merged.audio_rate) s_merged.audio_rate = x->audio_rate;
        for (size_t k = 0; k < x->option_count && s_option_count < sizeof s_options / sizeof s_options[0]; k++)
            s_options[s_option_count++] = x->options[k];
    }
    s_merged.power_on = m_power_on;
    s_merged.frame_begin = m_frame_begin;
    s_merged.frame_end = m_frame_end;
    s_merged.state_loaded = m_state_loaded;
    s_merged.tcp_setup = m_tcp_setup;
    s_merged.audio_mix = m_audio_mix;
    s_merged.input = m_input;
    s_merged.event = m_event;
    s_merged.options = s_options;
    s_merged.option_count = s_option_count;
    s_merged.option = m_option;
    cyc_interpolation_attach(&s_merged);
}

const CycHostExtras *cyc_host_extras(void) {
    init();
    return &s_merged;
}
