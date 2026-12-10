/* Opt-in character adapter. Decode the credited bundled PNG at activation;
 * a supported external PNG remains an optional developer override. */
#include "mm2_proto.h"
#include "mm2_proto_sheet.h"
#include "mm2_coop.h"
#include "mm2_net.h"
#ifdef NESRECOMP_NET
#include "nes_netplay_identity.h"
#endif
#include "mm2_bp.h"
#include "mm2_ws.h"
#include "cyc_host_extras.h"
#include "cyc_render.h"
#include "mod_runtime.h"
#include "mod_function_hooks.h"
#include "mod_savestate.h"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#include "stb_image.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int16_t x, y; uint16_t key; uint8_t palette; } Piece;
typedef struct { int n, width, height; Piece pieces[40]; } Pose;
enum { IDLE0, IDLE1, IDLE2, IDLE3, JUMP_GUARD, HURT,
    RUN0, RUN1, RUN2, JUMP_FIRE, FIRE_RUN0, FIRE_RUN1, FIRE_RUN2,
    FIRE_IDLE0, FIRE_IDLE1, JUMP_OPEN, LADDER0, LADDER1, LADDER_FIRE0, LADDER_FIRE1,
    SLIDE, TELEPORT, TELEPORT_PARTIAL, TELEPORT_FULL, LADDER_TOP0, LADDER_TOP1,
    THROW_IDLE, THROW_JUMP, THROW_RUN0, THROW_RUN1, THROW_RUN2,
    STEP0, STEP1, POSES };
typedef struct { int x, y, w, h, origin_x, y_adjust; } Rect;
static const Rect RECTS[POSES] = {
    {60,270,24,32,0,1}, {85,270,24,32,0,1}, {110,270,24,32,0,1}, {135,270,24,32,0,1},
    {160,270,32,32}, {51,336,32,32,0,6},
    {193,270,32,32,0,1}, {226,270,24,32,0,1}, {251,278,32,24,0,1}, {317,270,32,32,20,8},
    {350,270,32,32,0,1}, {383,278,32,24,0,1}, {416,270,32,32,0,1},
    {284,270,32,32,21,1}, {284,270,32,32,21,1}, {0,0,26,29,13,6},
    {67,303,24,32}, {67,303,24,32}, {99,303,26,32,19}, {132,303,26,32,19},
    {1,311,32,24,0,3}, {2,270,6,32},
    {35,270,24,32}, {9,270,25,32},
    {165,303,24,32}, {165,303,24,32},
    {193,303,30,32,15,1}, {223,303,32,29,17},
    {256,303,32,32,15}, {289,303,32,32,15}, {322,303,32,32,15},
    {110,270,24,32,0,1}, {135,270,24,32,0,1},
};
static Pose s_poses[POSES];
static Pose s_head_pose;
static uint32_t s_colors[6];
static uint32_t s_head_colors[6];
static uint32_t s_life_head[16*16];
static uint8_t s_tiles[MM2_TP_KEYS - MM2_TK_CHARACTER][16];
static int s_ncolors, s_ntiles, s_loaded, s_on;
static int s_start = 1;
static struct { uint8_t shield, damage, recoil, shots; } s_config = {0,1,1,3};
typedef struct {
    uint8_t magic[4], enabled, shield, damage, recoil, shots, pad;
    uint8_t selected, teleport, invincible, reserved;
    uint8_t reflected[2][2]; /* native lemon objects in the otherwise free slots 8/9 */
    uint64_t blocked, damage_hits, shot_limit;
    uint64_t reflected_shots;
} ProtoState;
static ProtoState S;
/* Enemy drops retain their creator, independently of the scene's actor.
 * Creation clears reused slots; this presentation state also rolls back. */
typedef struct {
    char magic[4];
    uint8_t stage;
    struct {uint8_t kind,seat,proto;} item[16];
} DropState;
static DropState D;
static uint8_t s_source_hash[32];
void mm2_proto_settings(uint8_t out[5]) {out[0]=(uint8_t)s_on;memcpy(out+1,&s_config,4);}
int mm2_proto_source_hash(uint8_t out[32]) {if(!s_loaded)return 0;memcpy(out,s_source_hash,32);return 1;}
static unsigned s_last_hit[6], s_last_recoil[2]; /* diagnostics, never simulation input */
int mm2_scene_get(void);

int mm2_proto_available(void) { return s_on; }
void mm2_proto_start_as(int proto) { s_start = proto != 0; }
int mm2_proto_enabled(void) { return s_on && (mm2_coop_enabled() ? mm2_coop_character(mm2_coop_seat()) : S.selected); }
int mm2_proto_composing(void) { return s_on && (mm2_coop_enabled() ? mm2_coop_character(mm2_coop_seat()) : (S.selected || S.teleport)); }
int mm2_proto_teleporting(void) { return s_on && S.teleport; }

static uint32_t pixel(const unsigned char *rgba, int x, int y) {
    const unsigned char *p = rgba + (y * 466 + x) * 4;
    return 0xFF000000u | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

static int colour_index(uint32_t c) {
    for (int i = 0; i < s_ncolors; i++) if (s_colors[i] == c) return i;
    if (s_ncolors == 6) return -1;
    s_colors[s_ncolors] = c;
    return s_ncolors++;
}

static int load_head(void) {
    int colors=0;
    memset(&s_head_pose,0,sizeof s_head_pose);
    memset(s_head_colors,0,sizeof s_head_colors);
    for(int i=0;i<256;i++)if(s_life_head[i]) {
        int n;for(n=0;n<colors;n++)if(s_head_colors[n]==s_life_head[i])break;
        if(n==colors){if(colors==6)return 0;s_head_colors[colors++]=s_life_head[i];}
    }
    for(int layer=0;layer<2;layer++)for(int ty=0;ty<16;ty+=8)for(int tx=0;tx<16;tx+=8) {
        uint8_t tile[16]={0};int any=0;
        for(int y=0;y<8;y++)for(int x=0;x<8;x++) {
            uint32_t c=s_life_head[(ty+y)*16+tx+x];if(!c)continue;
            int n;for(n=0;n<colors;n++)if(s_head_colors[n]==c)break;
            if(n/3!=layer)continue;
            int v=n%3+1;tile[y]|=(uint8_t)((v&1)<<(7-x));tile[y+8]|=(uint8_t)((v>>1)<<(7-x));any=1;
        }
        if(!any)continue;
        int key;for(key=0;key<s_ntiles;key++)if(!memcmp(tile,s_tiles[key],16))break;
        if(key>=MM2_TP_KEYS-MM2_TK_CHARACTER)return 0;
        if(key==s_ntiles){memcpy(s_tiles[key],tile,16);s_ntiles++;}
        Piece *p=&s_head_pose.pieces[s_head_pose.n++];
        p->x=(int16_t)(tx-8);p->y=(int16_t)(ty-8);p->key=(uint16_t)(MM2_TK_CHARACTER+key);p->palette=(uint8_t)layer;
    }
    s_head_pose.width=s_head_pose.height=16;
    return colors>0;
}

int mm2_proto_load(const char *sheet, char *why, size_t cap) {
    const unsigned char *encoded = MM2_PROTO_PNG;
    size_t bytes = sizeof MM2_PROTO_PNG;
    unsigned char override[44373];
    if (sheet && *sheet) {
        FILE *f = fopen(sheet, "rb");
        if (!f) { snprintf(why, cap, "Cannot open the character PNG"); return 0; }
        bytes = fread(override, 1, sizeof override, f);
        fclose(f);
        encoded = override;
    }
    if (bytes != 44372) { snprintf(why, cap, "Unsupported character sheet size"); return 0; }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < bytes; i++) {
        crc ^= encoded[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0);
    }
    if ((crc ^ 0xFFFFFFFFu) != 0x49CAFFC7u) {
        snprintf(why, cap, "Unsupported character PNG revision"); return 0;
    }
    int w, h, channels;
    unsigned char *rgba = stbi_load_from_memory(encoded, (int)bytes, &w, &h, &channels, 4);
    if (!rgba || w != 466 || h != 602) {
        stbi_image_free(rgba);
        snprintf(why, cap, "Unsupported or invalid character PNG"); return 0;
    }
    int jw,jh,jc;
    unsigned char *jump=stbi_load_from_memory(MM2_PROTO_JUMP_PNG,sizeof MM2_PROTO_JUMP_PNG,&jw,&jh,&jc,4);
    if(!jump || jw!=26 || jh!=29) {
        stbi_image_free(jump);stbi_image_free(rgba);
        snprintf(why,cap,"Invalid bundled jumping pose");return 0;
    }
    s_ncolors = s_ntiles = 0;
    memset(s_poses, 0, sizeof s_poses);
    uint32_t bg0 = pixel(rgba, 465, 269), bg1 = pixel(rgba, 60, 270);
    /* Keep the source colors for the menu portrait and the drop tile layers. */
    for(int y=0;y<16;y++)for(int x=0;x<16;x++) {
        uint32_t c=pixel(rgba,274+x,197+y);
        s_life_head[y*16+x]=(c==bg0 || c==bg1)?0:c;
    }
    int ok = 1;
    for (int p = 0; p < POSES && ok; p++) {
        const Rect *r = &RECTS[p];
        Pose *pose = &s_poses[p];
        pose->width = r->w; pose->height = r->h;
        for (int layer = 0; layer < 2 && ok; layer++)
            for (int ty = 0; ty < r->h && ok; ty += 8)
                for (int tx = 0; tx < r->w && ok; tx += 8) {
                    uint8_t tile[16] = {0};
                    int any = 0;
                    for (int y = 0; y < 8 && y + ty < r->h; y++)
                        for (int x = 0; x < 8 && x + tx < r->w; x++) {
                            /* Keep the standing legs planted; the supplied idle
                             * frames still animate the head, arms and scarf. */
                            const Rect *sample = p <= IDLE3 && ty + y >= 20 ? &RECTS[IDLE0] : r;
                            uint32_t c;
                            if(p==JUMP_OPEN) {
                                const unsigned char *q=jump+((ty+y)*jw+tx+x)*4;
                                if(!q[3])continue;
                                c=0xFF000000u|(uint32_t)q[0]<<16|(uint32_t)q[1]<<8|q[2];
                                if(c!=bg0 && c!=bg1) {
                                    /* The small PNG has one-level RGB rounding.
                                     * Snap only those near-matches to the sheet's
                                     * established palette, preserving its pixels. */
                                    int nearest=-1,distance=13;
                                    for(int i=0;i<s_ncolors;i++) {
                                        int dr=(int)q[0]-(int)((s_colors[i]>>16)&255);
                                        int dg=(int)q[1]-(int)((s_colors[i]>>8)&255);
                                        int db=(int)q[2]-(int)(s_colors[i]&255);
                                        int d=dr*dr+dg*dg+db*db;
                                        if(d<distance){distance=d;nearest=i;}
                                    }
                                    if(nearest<0){ok=0;continue;}
                                    c=s_colors[nearest];
                                }
                            } else c = pixel(rgba, sample->x + tx + x, sample->y + ty + y);
                            if (c == bg0 || c == bg1) continue;
                            int ci = colour_index(c);
                            if (ci < 0) { ok = 0; continue; }
                            if (ci / 3 != layer) continue;
                            int v = ci % 3 + 1;
                            tile[y] |= (uint8_t)((v & 1) << (7 - x));
                            tile[y + 8] |= (uint8_t)((v >> 1) << (7 - x));
                            any = 1;
                        }
                    if (!any) continue;
                    int key;
                    for (key = 0; key < s_ntiles; key++) if (!memcmp(tile, s_tiles[key], 16)) break;
                    if (pose->n == 40 || key >= MM2_TP_KEYS - MM2_TK_CHARACTER) { ok = 0; break; }
                    if (key == s_ntiles) { memcpy(s_tiles[key], tile, 16); s_ntiles++; }
                    Piece *part = &pose->pieces[pose->n++];
                    /* The cannon extends the crop on its left. Anchor the
                     * body, rather than recentering its expanded rectangle. */
                    part->x = (int16_t)(tx - (r->origin_x ? r->origin_x : r->w / 2));
                    /* Grounded crops need their own baseline. This moves art
                     * only; the native body and slide collision stay intact. */
                    part->y = (int16_t)(ty - r->h + 11 + r->y_adjust); /* OAM Y is displayed Y minus one. */
                    part->palette = (uint8_t)layer;
                    part->key = (uint16_t)(MM2_TK_CHARACTER + key);
                }
    }
    stbi_image_free(rgba);
    stbi_image_free(jump);
    if (!ok || s_ncolors != 6 || !load_head()) { snprintf(why, cap, "Unsupported character sheet palette or layout"); return 0; }
    for (int i = 0; i < s_ntiles; i++) mm2_tp_define(MM2_TK_CHARACTER + i, s_tiles[i]);
#ifdef NESRECOMP_NET
    uint8_t source_parts[64];
    nes_sha256(encoded,bytes,source_parts);
    nes_sha256(MM2_PROTO_JUMP_PNG,sizeof MM2_PROTO_JUMP_PNG,source_parts+32);
    nes_sha256(source_parts,sizeof source_parts,s_source_hash);
#endif
    s_loaded = 1;
    return 1;
}

uint32_t mm2_proto_color(int palette, int index) {
    return mm2_proto_color_for(palette,index,RAM(Z_weapon),mm2_charge_counter());
}
uint32_t mm2_proto_pickup_color(int index,int weapon,int proto,uint32_t outline,uint32_t light,uint32_t accent) {
    if(index<1 || index>3)return 0;
    if(proto && !weapon) {
        outline=0xFF000000u;
        for(int i=0;i<s_ncolors;i++) {
            uint32_t c=s_colors[i];unsigned r=(c>>16)&255,g=(c>>8)&255,b=c&255;
            if(r==g && g==b && r>32 && r<240)light=c;
            if(r>64 && r>g+b)accent=c;
        }
    }
    return index==1?outline:index==2?light:accent;
}
static int pickup_kind(int obj) {
    if(!s_on || !mm2_coop_enabled() || obj<16 || obj>31 || !(RAM(A_obj_flag+obj)&OBJ_EXISTS))return 0;
    int kind=RAM(A_obj_ptr+obj);
    return D.item[obj-16].kind==kind?kind:0;
}
int mm2_proto_pickup_flags(int obj) {
    if(mm2_scene_get()!=1)return 0;
    int kind=pickup_kind(obj);
    if(kind!=0x78 && kind!=0x79)return 0;
    return MM2_PART_PICKUP | (D.item[obj-16].proto?MM2_PART_PORTRAIT:0) | (D.item[obj-16].seat?32:0);
}
static int head_drop(int obj) {return pickup_kind(obj)==0x7B && D.item[obj-16].proto;}
static int drop_created(uint16_t addr) {
    (void)addr;if(!s_on || !mm2_coop_enabled() || cyc_mod_isolated())return 0;
    CycModRegs r;cyc_mod_regs(&r);if((r.p&1) || r.y>15)return 0;
    int kind=RAM(A_obj_ptr+16+r.y);
    if(kind==0x78 || kind==0x79 || kind==0x7B) {
        D.item[r.y].kind=(uint8_t)kind;D.item[r.y].seat=(uint8_t)mm2_coop_seat();D.item[r.y].proto=(uint8_t)mm2_proto_enabled();
    }
    return 0;
}
static int object_created(uint16_t addr) {
    (void)addr;if(!s_on || cyc_mod_isolated())return 0;
    CycModRegs r;cyc_mod_regs(&r);if(r.x<16)mm2_proto_forget_drop(r.x+16);return 0;
}
void mm2_proto_forget_drop(int obj) {if(obj>=16 && obj<32)memset(&D.item[obj-16],0,sizeof D.item[obj-16]);}
uint32_t mm2_proto_color_for(int palette,int index,int weapon,int charge) {
    return mm2_proto_color_values(palette,index,weapon,charge,cyc_render_color(17),cyc_render_color(18),cyc_render_color(19));
}
static uint32_t proto_weapon_color(uint32_t c,int weapon,int charge,uint32_t outline,uint32_t light,uint32_t accent) {
    if (weapon != 0 || (S.teleport && !S.selected)) {
        unsigned r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
        /* Atomic Fire's first charge flashes the outline before its armor
         * colors change. It uses the same native palette as later levels. */
        if (!(c & 0xFFFFFFu)) return outline;
        if (r == g && g == b && r > 32 && r < 240) return light;
        if (r > 64 && r > g + b) return accent;
    }
    if (s_on && weapon == 0 && g_bp.charge_flash && charge >= 32) {
        /* Proto Buster changes the outline to purple while charging; a full
         * charge also cycles through gold/yellow armor. Skin, scarf and the
         * white highlights retain their own colors throughout. */
        static const uint8_t full_phase[] = {0,1,2,1};
        int phase=charge>=92?full_phase[(charge>>1)&3]:(charge>>1)&1;
        unsigned r=(c>>16)&255,g=(c>>8)&255,b=c&255;
        if(!(c&0xFFFFFFu)) {
            if(phase==1)c=cyc_render_color_value(0x04);
            else if(phase==2)c=cyc_render_color_value(0x18);
        } else if(phase==2) {
            if(r>64 && r>g+b)c=cyc_render_color_value(0x28);
            else if(r==g && g==b && r>32 && r<240)c=cyc_render_color_value(0x39);
        }
    }
    return c;
}
uint32_t mm2_proto_color_values(int palette,int index,int weapon,int charge,uint32_t outline,uint32_t light,uint32_t accent) {
    if (palette < 0 || palette > 1 || index < 1 || index > 3) return 0;
    return proto_weapon_color(s_colors[palette * 3 + index - 1],weapon,charge,outline,light,accent);
}
uint32_t mm2_proto_head_color(int palette,int index,int weapon,int charge,uint32_t outline,uint32_t light,uint32_t accent) {
    if (palette < 0 || palette > 1 || index < 1 || index > 3) return 0;
    return proto_weapon_color(s_head_colors[palette * 3 + index - 1],weapon,charge,outline,light,accent);
}
void mm2_proto_life_icon(uint32_t *out,int W,int H,int left,int top,uint32_t background) {
    if(!s_loaded)return;
    for(int y=0;y<16;y++)for(int x=0;x<16;x++) {
        int dx=left+x,dy=top+y;
        if(dx<0 || dx>=W || dy<0 || dy>=H)continue;
        uint32_t c=s_life_head[y*16+x];
        out[dy*W+dx]=c?c:background;
    }
}

int mm2_proto_death_particle(int slot) {
    return mm2_proto_enabled() && RAM(Z_status) == 0 && slot >= 2 && slot <= 15 &&
        RAM((uint16_t)(A_obj_ptr + slot)) == 0x25;
}
uint32_t mm2_proto_effect_color(int palette, int index) {
    uint32_t native = cyc_render_color(16 + palette * 4 + index);
    if (index < 2) return native;
    for (int i = 0; i < s_ncolors; i++) {
        uint32_t c = s_colors[i];
        unsigned cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255;
        if (cr > 64 && cr > cg + cb)
            return index == 2 ? 0xFF000000u | (((c & 0xFEFEFEu) >> 1) + 0x7F7F7Fu) : c;
    }
    return native;
}

static void teleport_sound(uint8_t track) {
    /* The game's normal sound queue; samples/scripts remain in the local ROM. */
    int n = RAM(0x66);
    if (n < 16) { POKE((uint16_t)(0x580 + n), track); POKE(0x66, (uint8_t)(n + 1)); }
}

int mm2_proto_dispatch(void) {
    if (mm2_coop_enabled()) return 0;
    if (!s_on) return 0;
    if (!S.teleport && (RAM(Z_joy_new) & BTN_SELECT) && mm2_scene_get() == 1 &&
        RAM(Z_status) >= 3 && RAM(Z_status) <= 10 && !RAM(Z_scroll_dir) &&
        !RAM(Z_time_stopper) && !RAM(Z_out_of_screen) && RAM(A_obj_hp) &&
        mm2_slide_cancel_for_switch()) {
        mm2_charge_cancel();
        S.teleport = 1;
        S.invincible = RAM(Z_invincible);
        POKE(Z_hit_type, 0); POKE(Z_timer, 0);
        teleport_sound(0x3A);
        mm2_ws_refresh();
    }
    if (!S.teleport) return 0;
    POKE(Z_invincible, 2);
    return 1; /* a brief native-player pause while the beam travels */
}

static void frame_end(void *ctx) {
    (void)ctx;
    int stage=mm2_coop_enabled()?mm2_coop_world_stage():RAM(Z_stage);
    if(s_on && stage<14 && D.stage!=stage) {memset(D.item,0,sizeof D.item);D.stage=(uint8_t)stage;}
    if(s_on)for(int i=0;i<16;i++)if(D.item[i].kind && !pickup_kind(i+16))mm2_proto_forget_drop(i+16);
    for(int seat=0;seat<2;seat++)for(int i=0;i<2;i++) {
        int slot=8+i;
        int flag=mm2_coop_enabled()?mm2_coop_read(seat,(uint16_t)(A_obj_flag+slot)):RAM((uint16_t)(A_obj_flag+slot));
        int type=mm2_coop_enabled()?mm2_coop_read(seat,(uint16_t)(A_obj_ptr+slot)):RAM((uint16_t)(A_obj_ptr+slot));
        if(!(flag&OBJ_EXISTS) || type!=0x23)S.reflected[seat][i]=0;
    }
    if (!s_on || !S.teleport) return;
    if (S.teleport == 16) { S.selected ^= 1; teleport_sound(0x30); }
    if (++S.teleport > 32) {
        S.teleport = 0;
        POKE(Z_invincible, S.invincible);
        if (!S.selected) mm2_tp_release_range(MM2_TK_CHARACTER, MM2_TP_KEYS - MM2_TK_CHARACTER);
        mm2_ws_refresh();
    }
}

static int beam_offset(void) {
    if (!S.teleport) return 0;
    return -(S.teleport <= 16 ? S.teleport - 1 : 32 - S.teleport) * 16;
}

static int shield_up(void) {
    return mm2_proto_enabled() && !S.teleport && s_config.shield && RAM(Z_status) == 6 && !RAM(Z_hit_type) && !RAM(Z_timer) &&
        !mm2_slide_active() && !RAM(Z_out_of_screen);
}

static int native_hurt_effect(void) {
    if (RAM(Z_status) != 2 || RAM(A_obj_ptr) != 0x18) return 0;
    /* Frameset $18 draws sparks on frames 0/3/6/9, with two body frames
     * between. The native draw has already advanced the animation timer. */
    int frame = RAM(A_anim_hi);
    if (!RAM(A_anim_lo)) frame = frame ? frame - 1 : 9;
    return frame % 3 == 0;
}

static int body_pose(void) {
    int st = RAM(Z_status), firing = RAM(Z_hit_type) != 0;
    int throwing = RAM(Z_hit_type) == 3 && RAM(Z_weapon) != 0;
    if (S.teleport) return TELEPORT;
    int type=RAM(A_obj_ptr);
    if(type==0x1A || type==0x26) {
        /* The native sprite routine advances its timers before drawing the
         * previous frame. Follow that frame, including each three-tick pose. */
        int frame=RAM(A_anim_hi);if(frame && !RAM(A_anim_lo))frame--;
        if(frame==1)return type==0x1A?TELEPORT_FULL:TELEPORT_PARTIAL;
        if(frame==2)return type==0x1A?TELEPORT_PARTIAL:TELEPORT_FULL;
        return TELEPORT;
    }
    if (st == 0 || st == 1) return TELEPORT;
    if (st == 2) return native_hurt_effect() ? -1 : HURT;
    if (g_bp.slide && mm2_slide_active()) return SLIDE;
    if (st == 9 || st == 10) {
        if(firing)return RAM(Z_hit_type)==3?LADDER_FIRE1:LADDER_FIRE0;
        return st==10?LADDER_TOP0:LADDER0;
    }
    if (st == 6) return firing ? (throwing ? THROW_JUMP : JUMP_FIRE) : shield_up() ? JUMP_GUARD : JUMP_OPEN;
    if (st == 4 || st == 5) {
        /* Metal Blade's native grounded throw holds its standing pose even
         * while the controller continues moving the body. */
        if (throwing && RAM(Z_weapon) == 7) return THROW_IDLE;
        /* The supplied standing variants have a separate toe-only step.
         * Native state 4 holds it before the full running cycle starts. */
        if (st == 4) return throwing ? THROW_IDLE : firing ? FIRE_IDLE0 : STEP0 + ((RAM(0x1C) >> 3) & 1);
        static const int run[4] = {0,1,2,1};
        return (throwing ? THROW_RUN0 : firing ? FIRE_RUN0 : RUN0) + run[RAM(A_anim_hi) & 3];
    }
    if (firing) return throwing ? THROW_IDLE : FIRE_IDLE0 + ((RAM(0x1C) >> 3) & 1);
    return IDLE0 + ((RAM(0x1C) >> 3) & 3);
}

static int facing_right(void) {
    /* Climbing alternates arms/legs by mirroring the same back-facing pose.
     * Facing left/right only selects the cannon side while firing. */
    if((RAM(Z_status)==9 || RAM(Z_status)==10) && !RAM(Z_hit_type))
        return RAM(A_anim_hi)&1;
    return (RAM(A_obj_flag)&OBJ_FACING_RIGHT)!=0;
}

static int draw_pose(const Pose *pose,int obj,int portrait) {
    int x = bp_rel_x((int)RAM((uint16_t)(A_obj_screen + obj)) << 8 | RAM((uint16_t)(A_obj_x + obj)));
    /* Room scripts bump the logical page before the native OAM position has
     * crossed it. Keep the replacing body at that same native column. */
    if(!obj && RAM(Z_scroll_dir))x&=255;
    int y = RAM((uint16_t)(A_obj_y + obj)) + (obj == 0 ? beam_offset() : 0);
    int right = portrait ? 0 : facing_right();
    int next = RAM(0x06), priority = next >> 2;
    CycModRegs regs;
    cyc_mod_regs(&regs);
    for (int i = 0; i < pose->n; i++) {
        const Piece *p = &pose->pieces[i];
        int px = x + (right ? -p->x - 8 : p->x), py = y + p->y;
        int tile = mm2_tp_id(p->key), attr = p->palette | (right ? 0x40 : 0);
        if (py < 0 || py >= 0xEF) continue;
        int slot = px >= 0 && px <= 255 && next <= 0xFC ? next >> 2 : -1;
        if (px >= 0 && px <= 255 && slot < 0) {
            POKE(0x06, (uint8_t)next);
            mm2_sprites_character_overflow(obj);
            regs.p |= 1; cyc_mod_set_regs(&regs); return 1;
        }
        int part = BP_WIDE_PART(px, py, tile, attr, slot, slot >= 0 ? slot : priority);
        mm2_sprites_mark_character(part,p->key);
        if(portrait)mm2_sprites_mark_pickup(part,MM2_PART_PORTRAIT | (D.item[obj-16].seat?32:0));
        if (slot >= 0 || part >= 0) mm2_tp_note(p->key, slot, part);
        if (slot >= 0) {
            POKE((uint16_t)(A_oam + next), (uint8_t)py);
            POKE((uint16_t)(A_oam + next + 1), (uint8_t)tile);
            POKE((uint16_t)(A_oam + next + 2), (uint8_t)attr);
            POKE((uint16_t)(A_oam + next + 3), (uint8_t)px);
            next += 4;
        }
    }
    POKE(0x06, (uint8_t)next);
    if (next >= 256) { regs.p |= 1; mm2_sprites_character_overflow(obj); }
    else regs.p &= (uint8_t)~1;
    cyc_mod_set_regs(&regs);
    return 1;
}

int mm2_proto_draw(void) {
    if(!mm2_proto_composing() || !s_loaded || mm2_scene_get()!=1 || RAM(Z_sprite_slot)!=0)return 0;
    int pose=body_pose();
    return pose<0?0:draw_pose(&s_poses[pose],0,0);
}
int mm2_proto_item_draw(void) {
    int obj=RAM(Z_sprite_slot);
    return s_loaded && mm2_scene_get()==1 && head_drop(obj)?draw_pose(&s_head_pose,obj,1):0;
}
static int extra_pose(const Pose *pose,int obj,int rel,int portrait) {
    int y = RAM((uint16_t)(A_obj_y + obj)) + (obj == 0 ? beam_offset() : 0);
    int right = portrait ? 0 : facing_right();
    for (int i = 0; i < pose->n; i++) {
        const Piece *p = &pose->pieces[i];
        int px = rel + (right ? -p->x - 8 : p->x), py = y + p->y;
        if (py < 0 || py >= 0xEF) continue;
        int part = mm2_sprites_character_extra(px, py, mm2_tp_id(p->key), p->palette | (right ? 0x40 : 0), obj);
        mm2_sprites_mark_character(part,p->key);
        if(portrait)mm2_sprites_mark_pickup(part,MM2_PART_PORTRAIT | (D.item[obj-16].seat?32:0));
        if (part >= 0) mm2_tp_note(p->key, -1, part);
    }
    return 1;
}
int mm2_proto_extra(int obj,int rel) {
    if(s_loaded && head_drop(obj))return extra_pose(&s_head_pose,obj,rel,1);
    if(!mm2_proto_composing() || (obj!=0 && !mm2_charge_kind(obj)))return 0;
    if(obj!=0)return mm2_charge_extra(obj,rel);
    int pose=body_pose();return pose<0?0:extra_pose(&s_poses[pose],0,rel,0);
}

int mm2_proto_tile_pixel(int key,int row,int bit) {
    key-=MM2_TK_CHARACTER;
    if(key<0 || key>=s_ntiles || row<0 || row>7 || bit<0 || bit>7)return 0;
    return ((s_tiles[key][row]>>bit)&1)|(((s_tiles[key][row+8]>>bit)&1)<<1);
}

static int damage_hook(uint16_t addr) {
    if(mm2_coop_learner() && mm2_coop_seat()==1) {
        /* Keep the native STA/hurt path, including knockback, but make its
         * health result nonfatal for either learner character. */
        CycModRegs r;cyc_mod_regs(&r);r.a=28;
        r.p=(uint8_t)((r.p&~0xC3)|1);cyc_mod_set_regs(&r);return 0;
    }
    if (!mm2_proto_enabled()) return 0;
    (void)addr;
    CycModRegs r;
    cyc_mod_regs(&r);
    int hp = RAM(A_obj_hp), damage = (hp - r.a) & 255;
    s_last_hit[0] = addr == 0xA571; s_last_hit[1] = r.y;
    s_last_hit[2] = damage; s_last_hit[4] = hp;
    damage *= s_config.damage;
    if (damage > 255) damage = 255;
    int result = hp - damage;
    s_last_hit[3] = damage; s_last_hit[5] = result < 0 ? 0 : (unsigned)result;
    r.a = (uint8_t)result;
    r.p = (uint8_t)((r.p & ~0xC3) | (result >= 0 ? 1 : 0) | (r.a == 0 ? 2 : 0) |
        (r.a & 0x80) | (((hp ^ damage) & (hp ^ r.a) & 0x80) ? 0x40 : 0));
    cyc_mod_set_regs(&r);
    S.damage_hits++;
    return 0; /* original STA, death test, and hit response still execute */
}

static int recoil_hook(uint16_t addr) {
    if (!mm2_proto_enabled()) return 0;
    (void)addr;
    int speed = (RAM(A_xspd) * 256 + RAM(A_xspd_frac)) * s_config.recoil;
    s_last_recoil[0] = RAM(A_xspd) * 256 + RAM(A_xspd_frac); s_last_recoil[1] = speed;
    POKE(A_xspd, (uint8_t)(speed >> 8)); POKE(A_xspd_frac, (uint8_t)speed);
    return 0;
}

int mm2_proto_shot_available(void) {
    if (!mm2_proto_enabled()) return 1;
    int live = 0;
    for (int s = 2; s <= 4; s++) live += (RAM((uint16_t)(A_obj_flag + s)) & OBJ_EXISTS) != 0;
    return live < s_config.shots;
}
static int shot_hook(uint16_t addr) {
    (void)addr;
    if (mm2_proto_shot_available()) return 0;
    CycModRegs r; cyc_mod_regs(&r); r.p |= 1; cyc_mod_set_regs(&r);
    S.shot_limit++;
    return 1;
}

int mm2_proto_muzzle_y(int native_offset) {
    int offset=native_offset;
    if(mm2_proto_enabled() && !RAM(Z_weapon)) {
        int status=RAM(Z_status);
        /* Cannon centers in the supplied poses, relative to MM2's body
         * origin: ground/airborne +3, attached to a ladder -4. The airborne
         * firing body shares the accepted open-jump helmet/boot baseline. */
        offset=(status==9 || status==10)?-4:3;
        if(status==4 || status==5) {
            /* The middle running frame's cannon is one pixel higher. */
            static const uint8_t run[]={0,1,2,1};
            offset=status==5 && run[RAM(A_anim_hi)&3]==1?2:3;
        }
    }
    return (int)RAM(A_obj_y)+offset;
}
static int muzzle_hook(uint16_t addr) {
    (void)addr;
    CycModRegs r; cyc_mod_regs(&r);
    if (mm2_proto_enabled() && RAM(Z_weapon) == 0 && r.x >= 2 && r.x <= 4) {
        int y=mm2_proto_muzzle_y(0);
        if(y>=0 && y<240)POKE((uint16_t)(A_obj_y+r.x),(uint8_t)y);
        else POKE((uint16_t)(A_obj_flag+r.x),(uint8_t)(RAM((uint16_t)(A_obj_flag+r.x))&~OBJ_EXISTS));
    }
    return 0;
}

static int shield_hook(uint16_t addr) {
    (void)addr;
    if(mm2_coop_contact())return 1;
    if (s_on && S.teleport) { POKE(0x01, 0); return 1; }
    if (!shield_up()) return 0;
    CycModRegs r; cyc_mod_regs(&r);
    int slot = r.x;
    if (slot < 0x10 || slot >= 0x20) return 0;
    int type = RAM((uint16_t)(A_obj_ptr + slot));
    /* Small ballistic bullets only. Bodies, beams, leaves, explosives, large
     * boss attacks and all terrain hazards retain their native collision. */
    if (!(type == 0x35 || type == 0x5A || type == 0x6E || type == 0x6F)) return 0;
    int dx = ((int)RAM((uint16_t)(A_obj_screen + slot)) - RAM(A_obj_screen)) * 256 +
        RAM((uint16_t)(A_obj_x + slot)) - RAM(A_obj_x);
    int dy = (int)RAM((uint16_t)(A_obj_y + slot)) - RAM(A_obj_y);
    int right = (RAM(A_obj_flag) & OBJ_FACING_RIGHT) != 0;
    int front = right ? dx : -dx;
    if (front < 6 || front > 22 || dy < -20 || dy > 4 || RAM(0xBD)) return 0;
    POKE(0x01, 0); /* the skipped routine's no-contact result */
    POKE((uint16_t)(A_obj_flag + slot), (uint8_t)((RAM((uint16_t)(A_obj_flag + slot)) & ~OBJ_FACING_RIGHT) |
        (right ? OBJ_FACING_RIGHT : 0)));
    POKE((uint16_t)(A_xspd + slot), 4); POKE((uint16_t)(A_xspd_frac + slot), 0);
    POKE((uint16_t)(A_yspd + slot), 0); POKE((uint16_t)(A_yspd_frac + slot), 0);
    /* Turn the intercepted bullet into a native friendly lemon. Enemy bullets
     * cannot damage enemies merely by reversing their direction: the native
     * weapon collision loop only visits player slots 2..9. Spare slots 8/9
     * keep reflection independent of the two-shot buster limit. */
    for(int shot=8;shot<=9;shot++)if(!(RAM((uint16_t)(A_obj_flag+shot))&OBJ_EXISTS)) {
        static const uint16_t clear[]={A_obj_xfrac,A_obj_yfrac,A_obj_temp,A_yspd,A_yspd_frac,A_xspd_frac,A_anim_lo,A_anim_hi,A_obj_hp};
        for(int i=0;i<sizeof clear/sizeof *clear;i++)POKE((uint16_t)(clear[i]+shot),0);
        POKE((uint16_t)(A_obj_ptr+shot),0x23);
        POKE((uint16_t)(A_obj_flag+shot),(uint8_t)(0x81|(right?OBJ_FACING_RIGHT:0)));
        POKE((uint16_t)(A_obj_screen+shot),RAM((uint16_t)(A_obj_screen+slot)));
        POKE((uint16_t)(A_obj_x+shot),RAM((uint16_t)(A_obj_x+slot)));
        POKE((uint16_t)(A_obj_y+shot),RAM((uint16_t)(A_obj_y+slot)));
        POKE((uint16_t)(A_wcoll_index+shot),0);POKE((uint16_t)(A_xspd+shot),4);
        POKE((uint16_t)(A_obj_flag+slot),0);
        S.reflected[mm2_coop_seat()][shot-8]=1;S.reflected_shots++;break;
    }
    S.blocked++;
    return 1;
}

static int reflected_damage(uint16_t addr) {
    (void)addr;CycModRegs r;cyc_mod_regs(&r);
    if(s_on && r.x>=8 && r.x<=9 && S.reflected[mm2_coop_seat()][r.x-8] &&
       RAM((uint16_t)(A_obj_ptr+r.x))==0x23) {
        r.y=0;cyc_mod_set_regs(&r); /* buster damage even with a special weapon selected */
    }
    return 0;
}

typedef struct { const char *id; uint16_t addr; int (*fn)(uint16_t); } Site;
static const Site SITES[] = {
    {"mm2.proto.damage-enemy", 0xE5A1, damage_hook},
    {"mm2.proto.damage-boss", 0xA571, damage_hook},
    {"mm2.proto.recoil", 0xD361, recoil_hook},
    {"mm2.proto.shot-limit", 0xDA72, shot_hook},
    {"mm2.proto.muzzle", 0xDA8A, muzzle_hook},
    {"mm2.proto.shield", 0xE55A, shield_hook},
    {"mm2.proto.reflect-enemy",0xE645,reflected_damage},
    {"mm2.proto.reflect-boss",0xA5F4,reflected_damage},
    {"mm2.proto.drop-created",0xF2B5,drop_created},
    {"mm2.proto.object-created",0xD77C,object_created},
};

void mm2_proto_set(int enabled, int mode) {
    if(mm2_net_locked())return;
    if (enabled && !s_on) S.selected = (uint8_t)s_start;
    if (!enabled && s_on && S.teleport) { S.teleport = 0; POKE(Z_invincible, S.invincible); }
    if (!enabled && s_on) {
        mm2_tp_release_range(MM2_TK_CHARACTER, MM2_TP_KEYS - MM2_TK_CHARACTER);
        memset(&D,0,sizeof D);D.stage=255;
    }
    s_on = enabled && s_loaded;
    mode=mode!=0;
    s_config.shield=(uint8_t)mode;
    s_config.damage=(uint8_t)(1+mode);
    s_config.recoil=1;
    s_config.shots=(uint8_t)(3-mode);
    for (size_t i = 0; i < sizeof SITES / sizeof SITES[0]; i++)
        nes_mod_set_function_hook_enabled(SITES[i].id, s_on);
    mm2_bp_refresh_hooks(); mm2_ws_refresh();
}

static int record_get(uint8_t *buf, int cap) {
    if (cap < (int)sizeof S) return -1;
    memcpy(S.magic, "PM07", 4); S.enabled = (uint8_t)s_on;
    memcpy(&S.shield, &s_config, sizeof s_config);
    memcpy(buf, &S, sizeof S); return (int)sizeof S;
}
static int record_valid(const uint8_t *buf, int len) {
    if (!buf || len == 0) return !s_on;
    if (len != sizeof S || memcmp(buf, "PM07", 4)) return 0;
    ProtoState next; memcpy(&next, buf, sizeof next);
    for(int seat=0;seat<2;seat++)for(int i=0;i<2;i++)if(next.reflected[seat][i]>1)return 0;
    return buf[4] == s_on && !memcmp(buf + 5, &s_config, sizeof s_config) &&
        next.selected <= 1 && next.teleport <= 32;
}
static int record_set(const uint8_t *buf, int len) {
    if (!record_valid(buf, len)) return 0;
    if (len) memcpy(&S, buf, sizeof S); else memset(&S, 0, sizeof S);
    return 1;
}
static int drops_get(uint8_t *buf,int cap) {
    if(cap<(int)sizeof D)return -1;
    memcpy(D.magic,"PD01",4);memcpy(buf,&D,sizeof D);return sizeof D;
}
static int drops_valid(const uint8_t *buf,int len) {
    if(!len)return 1;
    if(!buf || len!=sizeof D || memcmp(buf,"PD01",4))return 0;
    DropState next;memcpy(&next,buf,sizeof next);
    for(int i=0;i<16;i++)if(next.item[i].seat>1 || next.item[i].proto>1 ||
        (next.item[i].kind && next.item[i].kind!=0x78 && next.item[i].kind!=0x79 && next.item[i].kind!=0x7B))return 0;
    return 1;
}
static int drops_set(const uint8_t *buf,int len) {
    if(!drops_valid(buf,len))return 0;
    if(len)memcpy(&D,buf,sizeof D);else{memset(&D,0,sizeof D);D.stage=255;}
    return 1;
}
static void power_on(void *ctx) {
    (void)ctx; memset(&S, 0, sizeof S);
    memset(&D,0,sizeof D);D.stage=255;
    S.selected = s_on && (mm2_coop_enabled() || s_start);
    memset(s_last_hit, 0, sizeof s_last_hit); memset(s_last_recoil, 0, sizeof s_last_recoil);
}
static void state_loaded(void *ctx) { (void)ctx; mm2_ws_refresh(); }
int mm2_proto_json(char *out, int cap) {
    int n=snprintf(out, (size_t)cap, "\"proto\":{\"on\":%d,\"pose\":%d,\"shield\":%d,\"blocks\":%llu,\"hits\":%llu,\"shot_limit\":%llu,\"last_hit\":[%u,%u,%u,%u,%u,%u],\"recoil\":[%u,%u],\"weapon\":%u,\"energy\":%u,\"lives\":%u,\"etanks\":%u,\"selected\":%u,\"teleport\":%u,\"mode\":%u,\"reflected\":%llu,\"drops\":[",
        s_on, s_on ? body_pose() : -1, shield_up(), (unsigned long long)S.blocked,
        (unsigned long long)S.damage_hits, (unsigned long long)S.shot_limit,
        s_last_hit[0], s_last_hit[1], s_last_hit[2], s_last_hit[3], s_last_hit[4], s_last_hit[5],
        s_last_recoil[0], s_last_recoil[1], RAM(Z_weapon), RAM(Z_weapon) ? RAM((uint16_t)(0x9B + RAM(Z_weapon))) : 0,
        RAM(0xA8), RAM(0xA7), S.selected, S.teleport,s_config.shield,(unsigned long long)S.reflected_shots);
    int first=1;
    for(int i=0;i<16 && n>=0 && n<cap;i++)if(pickup_kind(i+16)) {
        n+=snprintf(out+n,(size_t)(cap-n),"%s[%d,%u,%u,%u]",first?"":",",i+16,D.item[i].kind,D.item[i].seat,D.item[i].proto);first=0;
    }
    if(n>=0 && n<cap)n+=snprintf(out+n,(size_t)(cap-n),"]}");
    return n;
}
static const char *s_sheet;
static bool option(void *ctx, const char *name, const char *value) {
    (void)ctx;
    if (!strcmp(name, "--proto-sheet")) { s_sheet = value; return 1; }
    if (!strcmp(name, "--proto-start")) {
        if (strcmp(value, "megaman") && strcmp(value, "protoman")) return 0;
        mm2_proto_start_as(!strcmp(value, "protoman")); return 1;
    }
    if (!strcmp(name, "--protoman")) {
        int on = strcmp(value, "off") && strcmp(value, "0");
        char why[160];
        if (on && !mm2_proto_load(s_sheet, why, sizeof why)) {
            fprintf(stderr, "[Mods] Proto Man: %s\n", why); return 0;
        }
        mm2_proto_set(on,s_config.shield); return 1;
    }
    if (!strcmp(name,"--proto-mode")) {
        if(strcmp(value,"megaman") && strcmp(value,"protoman"))return 0;
        mm2_proto_set(s_on,!strcmp(value,"protoman"));return 1;
    }
    return 0;
}
static const CycHostOption OPTIONS[] = {
    {"--proto-sheet", true, "FILE: optional supported Proto Man PNG override (bundled by default)"},
    {"--proto-start", true, "megaman|protoman: solo starting character; Select still swaps"},
    {"--protoman", true, "on|off: Proto Man with bundled graphics"},
    {"--proto-mode", true, "megaman|protoman: normal reskin (default), or combined Proto Man abilities/drawbacks"},
};
const CycHostExtras *mm2_proto_extras(void) {
    static const CycHostExtras extras = { .power_on = power_on, .frame_end = frame_end, .state_loaded = state_loaded, .option = option,
        .options = OPTIONS, .option_count = sizeof OPTIONS / sizeof OPTIONS[0] };
    return &extras;
}
void mm2_proto_register(void) {
    for (size_t i = 0; i < sizeof SITES / sizeof SITES[0]; i++)
        nes_mod_register_function_entry_plugin(SITES[i].id, SITES[i].addr, SITES[i].fn);
    nes_mod_register_savestate_hook("mm2.protoman", record_get, record_set);
    nes_mod_register_savestate_validator("mm2.protoman", record_valid);
    nes_mod_register_savestate_hook("mm2.protoman.drops",drops_get,drops_set);
    nes_mod_register_savestate_validator("mm2.protoman.drops",drops_valid);
}
