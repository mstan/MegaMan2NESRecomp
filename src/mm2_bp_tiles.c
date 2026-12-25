/*
 * mm2_bp_tiles.c - the CHR tile allocator every backport graphic goes through.
 *
 * The backports draw Mega Man 4's art (the slide pose, its dust and hurt poses, the charged shot) in Mega Man 2,
 * whose sprite tiles live in CHR RAM.  The art needs tile ids; any fixed choice can be used by some item or enemy of
 * some stage (the large E-tank shares ids with Mega Man's ladder poses, some stages' enemies use low ids, ...), so the
 * ids are chosen per frame, at the end of the frame, when the OAM page is final:
 *
 *   draw      a feature writes its OAM entries and wide parts with a placeholder tile id and notes each
 *             (mm2_tp_note: key, OAM slot, wide part);
 *   resolve   (frame end, only when the sprite pass finished) every id used by a part that is not ours - the OAM page
 *             and the widescreen list, whose parts in the margins have no OAM slot - is off limits; each key drawn gets
 *             an id outside that set (keeping the one it has while it stays free, else the first free id from $FF
 *             down), the entries are retiled, and CHR RAM is changed to match: ids a key takes are saved first,
 *             ids a key gives up are restored (only while they still hold our pixels: the game may have loaded
 *             something else there, which then stays).
 *
 * A frame without a finished sprite pass (a lag frame: the page of the frame before is on screen again) changes
 * nothing.  All of it is between frames, so the PPU never draws a half-changed table.
 */
#include "mm2_bp.h"
#include "mm2_coop.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_ENT = 320 };

typedef struct { int16_t part; int8_t slot; uint16_t key; } Ent;

typedef struct {
    uint16_t held[256];             /* 0 free, else key + 1: this CHR tile holds that key's pixels */
    uint8_t  backup[256][16];       /* what the game had in a held tile */
    uint8_t  id[MM2_TP_KEYS];       /* the id a key is drawn with (valid while has) */
    uint8_t  has[MM2_TP_KEYS];
    uint16_t nent;
    Ent      ent[MAX_ENT];
    uint64_t mine;                  /* OAM slots written by our entries this page */
} Tp;
static Tp T;
static uint8_t s_pix[MM2_TP_KEYS][16];
static uint8_t s_def[MM2_TP_KEYS];
static uint64_t s_stat[8];
enum { ST_CLASH, ST_TAKE, ST_GIVE, ST_OVERFLOW, ST_REPLACED };

/* Each co-op seat draws its backport tiles (keys below MM2_TK_CHARACTER)
 * under its own key range, so two seats' frames never share a key. */
static const int SEAT_BASE[MM2_COOP_SEATS]={0,1024,1152};
static int seat_key(int key) {
    int seat=mm2_coop_seat();
    return key>=0 && key<MM2_TK_CHARACTER && seat>0 && seat<MM2_COOP_SEATS?key+SEAT_BASE[seat]:key;
}

/* Immutable donor poses are available to every logical player regardless
 * of which player owned the context when the feature was enabled. */
void mm2_tp_define_shared(int key,const uint8_t *pix16) {
    if(key<0 || key>=MM2_TK_CHARACTER)return;
    for(int seat=0;seat<MM2_COOP_SEATS;seat++) {
        memcpy(s_pix[key+SEAT_BASE[seat]],pix16,16);s_def[key+SEAT_BASE[seat]]=1;
    }
}

void mm2_tp_define(int key, const uint8_t *pix16) {
    if(key>=0 && key<MM2_TK_CHARACTER) {
        if(!mm2_coop_enabled())for(int seat=1;seat<MM2_COOP_SEATS;seat++) {
            memcpy(s_pix[key+SEAT_BASE[seat]],pix16,16);s_def[key+SEAT_BASE[seat]]=1;
        }
        key=seat_key(key);
    }
    if (key < 0 || key >= MM2_TP_KEYS) return;
    memcpy(s_pix[key], pix16, 16);
    s_def[key] = 1;
}

/* the tile id a key is drawn with right now: the placeholder written while drawing (resolve replaces it) */
int mm2_tp_id(int key) {
    key=seat_key(key);
    return key >= 0 && key < MM2_TP_KEYS && T.has[key] ? T.id[key] : 0xFF;
}

void mm2_tp_note(int key, int oam_slot, int part) {
    key=seat_key(key);
    if (T.nent >= MAX_ENT) { s_stat[ST_OVERFLOW]++; return; }
    if (key < 0 || key >= MM2_TP_KEYS || !s_def[key]) return;
    T.ent[T.nent].key = (uint16_t)key;
    T.ent[T.nent].slot = (int8_t)oam_slot;
    T.ent[T.nent].part = (int16_t)part;
    T.nent++;
    if (oam_slot >= 0 && oam_slot < 64) T.mine |= 1ull << oam_slot;
}

int mm2_tp_page_has_entries(void) { return T.nent != 0; }

static const uint8_t *chr_tile(int id) {
    size_t n = 0;
    const uint8_t *c = cyc_chr_ram(&n);
    return c && (size_t)(id * 16 + 16) <= n ? c + id * 16 : NULL;
}

/* ---- the plan: which key gets which id, from the page as it is now ---- */
typedef struct {
    uint8_t want[MM2_TP_KEYS], id[MM2_TP_KEYS];   /* key drawn this page, the id it gets */
    int     any;
} Plan;

static void plan(Plan *p) {
    memset(p, 0, sizeof *p);
    uint8_t used[256] = { 0 }, mypart[32] = { 0 };
    for (int e = 0; e < T.nent; e++) {
        p->want[T.ent[e].key] = 1;
        p->any = 1;
        if (T.ent[e].part >= 0 && (T.ent[e].part >> 3) < (int)sizeof mypart) mypart[T.ent[e].part >> 3] |= (uint8_t)(1 << (T.ent[e].part & 7));
    }
    if (!p->any) return;
    for (int s = 0; s < 64; s++) {
        if (T.mine >> s & 1) continue;
        if (RAM((uint16_t)(A_oam + s * 4)) >= 0xEF) continue;
        used[RAM((uint16_t)(A_oam + s * 4 + 1))] = 1;
    }
    /* the widescreen list: parts in the margins hold no OAM slot but are drawn with real tiles */
    for (int i = 0, n = BP_PAGE_PARTS(); i < n; i++) {
        if (i >> 3 < (int)sizeof mypart && (mypart[i >> 3] >> (i & 7) & 1)) continue;
        int t = BP_PAGE_PART_TILE(i);
        if (t >= 0) used[t & 255] = 1;
    }
    uint8_t taken[256] = { 0 }, kept[MM2_TP_KEYS] = { 0 };
    for (int k = 0; k < MM2_TP_KEYS; k++) {            /* keep what a key has while it is free */
        if (!p->want[k] || !T.has[k] || used[T.id[k]] || taken[T.id[k]]) continue;
        p->id[k] = T.id[k];
        taken[T.id[k]] = 1;
        kept[k] = 1;
    }
    int next = 255;
    for (int k = 0; k < MM2_TP_KEYS; k++) {
        if (!p->want[k] || kept[k]) continue;
        while (next >= 0 && (used[next] || taken[next])) next--;
        if (next < 0) { s_stat[ST_OVERFLOW]++; p->want[k] = 0; continue; }    /* unreachable: a page uses far fewer than 256 tiles */
        p->id[k] = (uint8_t)next;
        taken[next] = 1;
    }
}

/* whether the keys a plan keeps are exactly those already placed (no CHR change, no retile needed) */
static int plan_changes(const Plan *p) {
    for (int k = 0; k < MM2_TP_KEYS; k++) {
        if (p->want[k]) {
            if (!T.has[k] || T.id[k] != p->id[k]) return 1;
            const uint8_t *cur = chr_tile(p->id[k]);
            if (cur && memcmp(cur, s_pix[k], 16)) return 1;       /* the game replaced it: ours goes back in */
        } else if (T.has[k]) return 1;
    }
    return 0;
}

int mm2_tp_pending(void) {
    if (!mm2_bp_pass_done()) return 0;
    Plan p;
    plan(&p);
    return plan_changes(&p);
}

static void upload(int id, const uint8_t *pix) { mm2_bp_chr_upload((uint16_t)(id * 16), pix); }

/* give a held tile back to the game */
static void give_back(int id) {
    int k = T.held[id] - 1;
    if (k < 0) return;
    const uint8_t *cur = chr_tile(id);
    if (cur && !memcmp(cur, s_pix[k], 16)) upload(id, T.backup[id]);     /* only if it is still ours */
    T.held[id] = 0;
    s_stat[ST_GIVE]++;
}

static void take(int id, int key) {
    const uint8_t *cur = chr_tile(id);
    if (T.held[id]) {
        int old = T.held[id] - 1;
        if (cur && memcmp(cur, s_pix[old], 16)) memcpy(T.backup[id], cur, 16);   /* the game wrote it meanwhile: that is the new original */
    } else if (cur) memcpy(T.backup[id], cur, 16);
    upload(id, s_pix[key]);
    T.held[id] = (uint16_t)(key + 1);
    s_stat[ST_TAKE]++;
}

/* Frame end, the page final (the sprite pass finished): choose ids, retile the entries, change CHR RAM. */
void mm2_tp_frame_end(void) {
    if (!mm2_bp_pass_done()) return;                 /* no page this frame: the last one (and its tiles) stays */
    Plan p;
    plan(&p);
    /* release what is no longer drawn, or moves */
    for (int k = 0; k < MM2_TP_KEYS; k++) {
        if (!T.has[k]) continue;
        if (!p.want[k] || p.id[k] != T.id[k]) {
            int id = T.id[k];
            int others = 0;                          /* another key now takes this id: take() handles the hand-over */
            for (int j = 0; j < MM2_TP_KEYS; j++) if (j != k && p.want[j] && p.id[j] == id) others = 1;
            if (!others && T.held[id] == k + 1) give_back(id);
            T.has[k] = 0;
        }
    }
    for (int k = 0; k < MM2_TP_KEYS; k++) {
        if (!p.want[k]) continue;
        if (!(T.has[k] && T.id[k] == p.id[k] && T.held[p.id[k]] == k + 1)) take(p.id[k], k);
        else {
            const uint8_t *cur = chr_tile(p.id[k]);
            if (cur && memcmp(cur, s_pix[k], 16)) {       /* the game wrote a tile of its own into an id we hold */
                memcpy(T.backup[p.id[k]], cur, 16);
                upload(p.id[k], s_pix[k]);
                s_stat[ST_REPLACED]++;
            }
        }
        T.id[k] = p.id[k];
        T.has[k] = 1;
    }
    /* retile what was drawn with placeholders */
    for (int e = 0; e < T.nent; e++) {
        uint8_t id = T.id[T.ent[e].key];
        if (T.ent[e].slot >= 0) POKE((uint16_t)(A_oam + T.ent[e].slot * 4 + 1), id);
        BP_SET_PART_TILE(T.ent[e].part, id);
    }
    /* self-check: nothing but ours draws the ids we hold (the clash counter stays 0) */
    if (p.any) {
        uint8_t ours[256] = { 0 };
        for (int k = 0; k < MM2_TP_KEYS; k++) if (T.has[k]) ours[T.id[k]] = 1;
        for (int s = 0; s < 64; s++) {
            if (T.mine >> s & 1) continue;
            if (RAM((uint16_t)(A_oam + s * 4)) >= 0xEF) continue;
            uint8_t t = RAM((uint16_t)(A_oam + s * 4 + 1));
            if (ours[t]) {
                s_stat[ST_CLASH]++;
                if (getenv("MM2BP_CLASH_LOG")) fprintf(stderr, "[clash] frame %llu slot %d tile %02X\n", (unsigned long long)mm2_bp_frame(), s, t);
                break;
            }
        }
        uint8_t mine_part[32] = { 0 };                 /* the widescreen list too (parts in the margins) */
        for (int e = 0; e < T.nent; e++)
            if (T.ent[e].part >= 0 && (T.ent[e].part >> 3) < (int)sizeof mine_part) mine_part[T.ent[e].part >> 3] |= (uint8_t)(1 << (T.ent[e].part & 7));
        for (int i = 0, n = BP_PAGE_PARTS(); i < n; i++) {
            if (i >> 3 < (int)sizeof mine_part && (mine_part[i >> 3] >> (i & 7) & 1)) continue;
            int t = BP_PAGE_PART_TILE(i);
            if (t >= 0 && ours[t & 255]) {
                s_stat[ST_CLASH]++;
                if (getenv("MM2BP_CLASH_LOG")) fprintf(stderr, "[clash] frame %llu wide part %d tile %02X\n", (unsigned long long)mm2_bp_frame(), i, t);
                break;
            }
        }
    }
    T.nent = 0;
    T.mine = 0;
}

/* A BP01 record borrowed tile ids outright (fixed slots, or the charge's pool): adopt each one that still holds our
 * pixels as this key's tile, so the page in the state keeps drawing with it and the next frame end moves or returns it. */
void mm2_tp_adopt_v1(int key, int id, const uint8_t *backup) {
    const uint8_t *cur = chr_tile(id);
    if (key < 0 || key >= MM2_TP_KEYS || !s_def[key] || !cur || memcmp(cur, s_pix[key], 16) || T.held[id] || T.has[key]) return;
    T.held[id] = (uint16_t)(key + 1);
    memcpy(T.backup[id], backup, 16);
    T.id[key] = (uint8_t)id;
    T.has[key] = 1;
}

/* a feature is turned off: its keys' tiles go back at once (between frames) */
void mm2_tp_release_range(int first, int count) {
    for (int k = first; k < first + count && k < MM2_TP_KEYS; k++) {
        if (!T.has[k]) continue;
        int id = T.id[k];
        if (T.held[id] == k + 1) give_back(id);
        T.has[k] = 0;
    }
    int n = 0;
    for (int e = 0; e < T.nent; e++)
        if (T.ent[e].key < first || T.ent[e].key >= first + count) T.ent[n++] = T.ent[e];
    T.nent = (uint16_t)n;
}

void mm2_tp_reset(void) {
    memset(&T, 0, sizeof T);
    memset(s_stat, 0, sizeof s_stat);
}

uint64_t mm2_tp_clashes(void) { return s_stat[ST_CLASH]; }
int mm2_tp_held_count(void) { int n = 0; for (int i = 0; i < 256; i++) n += T.held[i] != 0; return n; }

int mm2_tp_state_get(uint8_t *buf, int cap) {
    size_t size=sizeof T+sizeof s_pix+sizeof s_def;
    if ((size_t)cap < size) return -1;
    memcpy(buf, &T, sizeof T);
    /* Personal weapon tiles change while playing. A held key may be released
     * before it is drawn again after loading, so its exact pixels are state. */
    memcpy(buf+sizeof T,s_pix,sizeof s_pix);
    memcpy(buf+sizeof T+sizeof s_pix,s_def,sizeof s_def);
    return (int)size;
}
void mm2_tp_native_poke(uint16_t offset, uint8_t value) {
    if(mm2_coop_native_chr(offset,value))return;
    if (offset >= 0x1000) return;
    int tile = offset >> 4;
    if (T.held[tile]) T.backup[tile][offset & 15] = value;
    else cyc_mod_chr_poke(offset, value);
}
uint8_t mm2_tp_native_byte(uint16_t offset) {
    if(offset>=0x1000)return 0;
    if(T.held[offset>>4])return T.backup[offset>>4][offset&15];
    size_t n=0;const uint8_t *chr=cyc_chr_ram(&n);return chr && offset<n?chr[offset]:0;
}
int mm2_tp_state_set(const uint8_t *buf, int len) {
    if (len != (int)(sizeof T+sizeof s_pix+sizeof s_def)) return 0;
    Tp next;
    memcpy(&next, buf, sizeof next);
    if (next.nent > MAX_ENT) return 0;
    for (int i = 0; i < next.nent; i++)
        if (next.ent[i].key >= MM2_TP_KEYS || next.ent[i].slot < -1 || next.ent[i].slot >= 64 ||
            next.ent[i].part < -1 || next.ent[i].part >= 256) return 0;
    for (int i = 0; i < 256; i++) if (next.held[i] > MM2_TP_KEYS) return 0;
    for (int k = 0; k < MM2_TP_KEYS; k++)
        if (next.has[k] > 1 || (next.has[k] && next.held[next.id[k]] != k + 1)) return 0;
    const uint8_t *defined=buf+sizeof T+sizeof s_pix;
    for(int k=0;k<MM2_TP_KEYS;k++)if(defined[k]>1)return 0;
    memcpy(&T, &next, sizeof T);
    memcpy(s_pix,buf+sizeof T,sizeof s_pix);
    memcpy(s_def,defined,sizeof s_def);
    return 1;
}

int mm2_tp_json(char *buf, int cap) {
    return snprintf(buf, (size_t)cap, "\"tiles\":{\"held\":%d,\"clash\":%llu,\"take\":%llu,\"give\":%llu,\"overflow\":%llu,\"replaced\":%llu}", mm2_tp_held_count(),
                    (unsigned long long)s_stat[ST_CLASH], (unsigned long long)s_stat[ST_TAKE], (unsigned long long)s_stat[ST_GIVE],
                    (unsigned long long)s_stat[ST_OVERFLOW], (unsigned long long)s_stat[ST_REPLACED]);
}
