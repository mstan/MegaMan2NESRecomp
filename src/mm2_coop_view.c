/* Presentation consumes immutable per-seat snapshots; no simulation runs here. */
#include "mm2_coop.h"
#include "mm2_coop_menu.h"
#include "mm2_bp.h"
#include "mm2_proto.h"
#include "mm2_ws.h"
#include "cyc_render.h"
#include "cyc_video.h"
#include "cyc_interpolation.h"
#include "mod_savestate.h"
#include "mod_function_hooks.h"
#include <string.h>
#include <stdio.h>

static uint8_t s_meters[MM2_COOP_SEATS][2][8*56],s_boss[8*56];
static int s_hud_valid,s_boss_on;
int mm2_coop_view_json(char *out,int cap) {
    return snprintf(out,cap,"\"coop_view\":{\"hud_valid\":%d}",s_hud_valid);
}
static uint32_t s_panel[MM2_COOP_SEATS][256*240];
static uint32_t s_transition_bg[256*240];
static uint8_t s_opaque[CYC_VIDEO_MAX_WIDTH*240];
typedef struct {char magic[4];uint8_t valid[64],color[64][3];} RegionalPalette;
static RegionalPalette s_palette;
void mm2_coop_view_reset(void) {s_hud_valid=s_boss_on=0;memset(&s_palette,0,sizeof s_palette);}
static int fish_item(int world) {
    int chosen=-1,best=65536;
    for(int idx=0;idx<64;idx++) {
        int screen=mm2_world_bank_byte(3,(uint16_t)(0xBA00+idx));if(screen==255)break;
        if(mm2_world_bank_byte(3,(uint16_t)(0xBAC0+idx))!=0x0F)continue;
        int x=screen*256+mm2_world_bank_byte(3,(uint16_t)(0xBA40+idx)),distance=x-world;
        if(distance<0)distance=-distance;
        if(distance<best){best=distance;chosen=idx;}
    }
    return chosen;
}
static int fish_palette_hook(uint16_t addr) {
    (void)addr;
    if(!mm2_coop_enabled() || mm2_coop_world_stage()!=3 || cyc_mod_isolated())return 0;
    CycModRegs r;cyc_mod_regs(&r);if(r.x<16 || r.x>=32 || r.y<2)return 0;
    int type=RAM(RAM_aobject_pointer+r.x);
    if(type!=0x0F && type!=0x11)return 0;
    /* The native item index survives defeat; the live spawn tag is cleared
     * before Anko finishes its palette animation. */
    int tag=RAM((uint16_t)(0x120+r.x-16));
    if(tag>=64)return 0;
    int world=mm2_world_bank_byte(3,(uint16_t)(0xBA00+tag))*256+
        mm2_world_bank_byte(3,(uint16_t)(0xBA40+tag)),idx=fish_item(world);
    if(idx>=0) {
        for(int i=0;i<3;i++)s_palette.color[idx][i]=(uint8_t)(mm2_world_prg_byte(14,(uint16_t)(0x99F9+r.y-2+i))&63);
        s_palette.valid[idx]=1;
    }
    return 0;
}
static int palette_get(uint8_t *out,int cap) {
    if(cap<sizeof s_palette)return -1;
    memcpy(s_palette.magic,"CP01",4);memcpy(out,&s_palette,sizeof s_palette);return sizeof s_palette;
}
static int palette_valid(const uint8_t *in,int len) {
    if(!len)return 1;
    if(!in || len!=sizeof s_palette || memcmp(in,"CP01",4))return 0;
    RegionalPalette p;memcpy(&p,in,sizeof p);
    for(int i=0;i<64;i++) {
        if(p.valid[i]>1)return 0;
        for(int c=0;c<3;c++)if(p.color[i][c]>63)return 0;
    }
    return 1;
}
static int palette_set(const uint8_t *in,int len) {
    if(!palette_valid(in,len))return 0;
    if(!len)memset(&s_palette,0,sizeof s_palette);else memcpy(&s_palette,in,sizeof s_palette);
    return 1;
}
typedef struct {
    char magic[4];uint8_t meters[MM2_COOP_SEATS][2][8*56],boss[8*56];
    uint8_t valid,boss_on;
} ViewSnapshot;
static int view_get(uint8_t *out,int cap) {
    if(cap<sizeof(ViewSnapshot))return -1;
    ViewSnapshot v={0};memcpy(v.magic,"CV03",4);
    memcpy(v.meters,s_meters,sizeof s_meters);memcpy(v.boss,s_boss,sizeof s_boss);
    v.valid=(uint8_t)s_hud_valid;v.boss_on=(uint8_t)s_boss_on;memcpy(out,&v,sizeof v);return sizeof v;
}
static int view_valid(const uint8_t *in,int len) {
    if(!len)return !mm2_coop_enabled();
    if(!in||len!=sizeof(ViewSnapshot)||memcmp(in,"CV03",4))return 0;
    ViewSnapshot v;memcpy(&v,in,sizeof v);return v.valid<=1&&v.boss_on<=1;
}
static int view_set(const uint8_t *in,int len) {
    if(!view_valid(in,len))return 0;
    if(!len){s_hud_valid=s_boss_on=0;return 1;}
    ViewSnapshot v;memcpy(&v,in,sizeof v);
    memcpy(s_meters,v.meters,sizeof s_meters);memcpy(s_boss,v.boss,sizeof s_boss);
    s_hud_valid=v.valid;s_boss_on=v.boss_on;return 1;
}
void mm2_coop_view_register(void) {
    nes_mod_register_savestate_hook("mm2.coop.view",view_get,view_set);
    nes_mod_register_savestate_validator("mm2.coop.view",view_valid);
    nes_mod_register_function_entry_plugin("mm2.coop.fish-palette",0x998D,fish_palette_hook);
    nes_mod_register_savestate_hook("mm2.coop.palette",palette_get,palette_set);
    nes_mod_register_savestate_validator("mm2.coop.palette",palette_valid);
}

static void decode_bar(uint8_t *out,const uint8_t *oam,int first) {
    memset(out,0,8*56);int min=255;
    for(int i=0;i<7;i++)if(oam[(first+i)*4]<min)min=oam[(first+i)*4];
    for(int i=0;i<7;i++) {
        const uint8_t *p=oam+(first+i)*4;
        for(int y=0;y<8;y++) {
            int dy=p[0]-min+y;if(dy<0||dy>=56)continue;
            int r=(p[2]&128)?7-y:y;
            uint8_t lo=mm2_tp_native_byte((uint16_t)(p[1]*16+r)),hi=mm2_tp_native_byte((uint16_t)(p[1]*16+r+8));
            for(int x=0;x<8;x++) {
                int b=(p[2]&64)?x:7-x,v=((lo>>b)&1)|(((hi>>b)&1)<<1);
                if(v)out[dy*8+x]=(uint8_t)((p[2]&3)*4+v);
            }
        }
    }
}
void mm2_coop_hud_capture(void) {
    if(!mm2_coop_enabled() || cyc_mod_isolated())return;
    CycModRegs original;cyc_mod_regs(&original);
    s_boss_on=RAM(Z_boss_ai)!=0 && RAM(A_obj_hp+1)!=0;
    for(int seat=0;seat<mm2_coop_players();seat++) {
        if(!cyc_mod_isolate_begin())return;
        POKE(A_obj_hp,(uint8_t)mm2_coop_read(seat,A_obj_hp));
        int weapon=mm2_coop_read(seat,Z_weapon);POKE(Z_weapon,(uint8_t)weapon);
        for(int a=0x9C;a<=0xA6;a++)POKE((uint16_t)a,(uint8_t)mm2_coop_read(seat,(uint16_t)a));
        POKE(6,0);CycModRegs r=original;
        if(cyc_mod_call(0xCF5D,&r)) {
            int n=RAM(6)/4;uint8_t oam[256];memcpy(oam,mm2_bp_ram+A_oam,256);
            if(n>=7)decode_bar(s_meters[seat][0],oam,0);
            if(weapon && n>=14)decode_bar(s_meters[seat][1],oam,7);
            else memset(s_meters[seat][1],0,8*56);
            if(!seat && s_boss_on && n>=14)decode_bar(s_boss,oam,n-7);
        }
        cyc_mod_isolate_end();
    }
    s_hud_valid=1;
    cyc_mod_set_regs(&original);
}
static void pixel(uint32_t *out,int W,int H,int x,int y,uint32_t color) {
    if(x>=0&&x<W&&y>=0&&y<H)out[y*W+x]=color;
}
/* Small native-grid lettering for the shared-pod cue. No extra font asset
 * or simulation state is needed, including paused/current-build pictures. */
static uint64_t cue_letter(char c) {
    switch(c) {
    case '1':return 0x3884210c4ULL;
    case '2':return 0x7c444422eULL;
    case '3':return 0x3a304111fULL;
    case 'A':return 0x4631fc62eULL;
    case 'B':return 0x3e317c62fULL;
    case 'D':return 0x3e318c62fULL;
    case 'E':return 0x7c217843fULL;
    case 'F':return 0x4217843fULL;
    case 'G':return 0x3a31e862eULL;
    case 'I':return 0x7c842109fULL;
    case 'J':return 0x19294211cULL;
    case 'L':return 0x7c2108421ULL;
    case 'M':return 0x4631ad771ULL;
    case 'N':return 0x4739ace71ULL;
    case 'O':return 0x3a318c62eULL;
    case 'P':return 0x4217c62fULL;
    case 'R':return 0x45257c62fULL;
    case 'S':return 0x3a307062eULL;
    case 'T':return 0x10842109fULL;
    case 'W':return 0x4775ac631ULL;
    case 'Y':return 0x108422a31ULL;
    default:return 0;
    }
}
static void capsule_cue(uint32_t *out,int W,int H,int own) {
    int waiting=mm2_coop_capsule_waiter();if(waiting<0)return;
    int missing=mm2_coop_capsule_missing();
    int subject=own==waiting && missing>=0?missing:waiting;
    /* Characters name the seat; a roster with a repeated character, or no
     * character art, names the player number instead. */
    int character=mm2_proto_available()?mm2_coop_character(subject):MM2_CHAR_MEGAMAN,repeated=0;
    for(int seat=0;seat<mm2_coop_players();seat++)
        if(seat!=subject && (mm2_proto_available()?mm2_coop_character(seat):MM2_CHAR_MEGAMAN)==character)repeated=1;
    char name[24];
    if(repeated)snprintf(name,sizeof name,"PLAYER %d",subject+1);
    else snprintf(name,sizeof name,"%s",mm2_character_name(character));
    char label[40];snprintf(label,sizeof label,"%s%s",own==waiting?"WAIT FOR ":"JOIN ",name);
    int len=(int)strlen(label),left=(W-len*6+1)/2,top=H-11;
    for(int y=top-2;y<top+9;y++)for(int x=left-3;x<left+len*6+1;x++)
        pixel(out,W,H,x,y,0xFF000000u);
    for(int i=0;i<len;i++) {
        uint64_t bits=cue_letter(label[i]);
        for(int y=0;y<7;y++)for(int x=0;x<5;x++)if(bits&(1ULL<<(y*5+x)))
            pixel(out,W,H,left+i*6+x,top+y,0xFFFFFFFFu);
    }
}
void mm2_coop_hud(uint32_t *out,int W,int H,int own) {
    if(!mm2_coop_enabled())return;
    if(mm2_coop_menu_active()){mm2_coop_menu_draw(out,W,H,own);return;}
    if(!s_hud_valid)return;
    for(int seat=0;seat<mm2_coop_players();seat++) {
        if(own>=0&&seat!=own)continue;
        int top=8+(own<0?seat*76:0);
        for(int meter=0;meter<2;meter++)for(int y=0;y<56;y++)for(int x=0;x<8;x++) {
            if(!meter && !mm2_coop_show_health(seat))continue;
            int v=s_meters[seat][meter][y*8+x];
            if(v) {
                uint32_t color=mm2_coop_color(seat,v/4,v&3,0);
                int character=mm2_coop_character(seat);
                if(!meter && character && (color&0xFFFFFFu)) {
                    /* Tint a custom character's health bar: Proto Man red,
                     * Bass gold, so each player finds their own meter. */
                    static const unsigned tint[MM2_CHARACTERS][3]={{0,0,0},{255,64,64},{255,176,32}};
                    unsigned r=(color>>16)&255,g=(color>>8)&255,b=color&255;
                    color=0xFF000000u|((r*3+tint[character][0])/4<<16)|((g*3+tint[character][1])/4<<8)|(b*3+tint[character][2])/4;
                }
                pixel(out,W,H,8+meter*16+x,top+12+y,color);
            }
        }
    }
    if(s_boss_on)for(int y=0;y<56;y++)for(int x=0;x<8;x++) {
        int v=s_boss[y*8+x];if(v)pixel(out,W,H,W-16+x,20+y,cyc_render_color(16+v));
    }
    capsule_cue(out,W,H,own);
    mm2_coop_menu_draw(out,W,H,own);
}
static int actor_x(int slot) {
    return (RAM(RAM_aobject_screen+slot)<<8)|RAM(RAM_aobject_xcoord+slot);
}
static int light_visible(int slot,int cam) {
    int x=actor_x(slot);
    return (RAM(RAM_aobject_flag+slot)&128) && x+16>cam && x-16<cam+256;
}
static void background_palette(uint32_t out[16],int cam,int scripted) {
    for(int i=0;i<16;i++)out[i]=cyc_render_color(i);
    if(scripted || mm2_coop_menu_active() || !mm2_coop_independent())return;
    if(g_mm2_frame.stage==3) {
        int idx=fish_item(cam+128);
        if(idx>=0) {
            int room=mm2_world_bank_byte(3,(uint16_t)(0xBA00+idx))*256;
            if(cam>=room+256 || cam+255<room)return;
            int y=RAM((uint16_t)(0x140+idx))?2:mm2_world_prg_byte(14,0x9A01);
            for(int i=0;i<3;i++)out[9+i]=cyc_render_color_value(s_palette.valid[idx]?s_palette.color[idx][i]:
                mm2_world_prg_byte(14,(uint16_t)(0x99F9+y-2+i)));
        }
        return;
    }
    if(g_mm2_frame.stage!=4)return;
    int dark=0;
    for(int idx=0;idx<256;idx++) {
        int screen=mm2_world_bank_byte(4,(uint16_t)(0xB600+idx));if(screen==255)break;
        int x=screen*256+mm2_world_bank_byte(4,(uint16_t)(0xB700+idx));
        if(x>cam+255)break;
        int type=mm2_world_bank_byte(4,(uint16_t)(0xB900+idx));
        if(type==0x25 || type==0x27)dark=type==0x25;
    }
    int row=dark?3:0,level=-1,any_light=0;
    for(int slot=16;slot<32;slot++) {
        int type=RAM(RAM_aobject_pointer+slot);
        if((RAM(RAM_aobject_flag+slot)&128) && (type==0x23 || type==0x26 || type==0x28))any_light=1;
    }
    for(int slot=16;slot<32;slot++) {
        if(!light_visible(slot,cam))continue;
        int type=RAM(RAM_aobject_pointer+slot),counter=RAM(0x620+slot);
        if(counter>3)counter=3;
        if(dark && type==0x23) {
            int strength=3;
            for(int child=16;child<32;child++)
                if(light_visible(child,cam) && RAM(RAM_aobject_pointer+child)==0x26 && actor_x(child)==actor_x(slot)) {
                    strength=RAM(0x620+child);if(strength>3)strength=3;
                }
            if(strength>level)level=strength;
        } else if(dark && type==0x28) {
            if(3-counter>level)level=3-counter;
        } else if(dark && type==0x25 && level<0 && !any_light)row=counter;
        else if(!dark && type==0x27)row=3-counter;
    }
    if(level>=0)row=3+level;
    /* The native light/dark handlers animate these twelve background colors.
     * Choose their original ROM palette for this camera's local light source. */
    for(int i=0;i<12;i++)out[i]=cyc_render_color_value(mm2_world_prg_byte(14,(uint16_t)(0xA5D6+row*12+i)));
}
static void scene(uint32_t *out,int seat,int W) {
    const Mm2Frame *f=&g_mm2_frame;
    int subject=seat<0?0:mm2_coop_camera_seat(seat);
    int body=seat<0?0:mm2_coop_render_x(subject,f->cam,f->scroll_direction);
    int cam=body-128;
    if(seat<0) {
        int left=mm2_run_left(f->comp_left),right=mm2_run_right(f->comp_right);
        if(f->cam<left)left=f->cam;
        if(f->cam+256>right)right=f->cam+256;
        cam=mm2_coop_shared_left(mm2_view_left(f->cam,W,left,right,NULL),W,left,right);
    } else {
        int left=f->run_start*256,right=(f->run_end+1)*256-256;
        if(cam<left)cam=left;if(cam>right)cam=right;
    }
    /* A native room script owns the camera until the partner returns. Its
     * rasterized nametables contain the moving door/vertical scroll; the
     * ordinary independent world camera must not clamp that motion away. */
    int transition=(f->scroll_direction || f->native_arena || f->native_background) && !mm2_coop_menu_active();
    int captured=transition && W==256 && cyc_render_background(s_transition_bg);
    if(transition)cam=f->cam;
    uint32_t palette[16];background_palette(palette,cam,transition);
    for(int y=0;y<240;y++)for(int x=0;x<W;x++) {
        uint8_t tile=0,pal=0;int wx=cam+x;
        int ok=mm2_world_shadow_tile(f->stage,wx,y,&tile,&pal),v=0;
        int row=y&7,bit=7-(wx&7);
        if(transition && W==256) {
            int nx=(cyc_render_line_scroll_x(y)+x)&511,ny=cyc_render_line_scroll_y(y);
            uint16_t nt=(uint16_t)(0x2000+(nx/256)*0x400+(ny/240)*0x800);
            int tx=(nx&255)/8,ty=(ny%240)/8;
            tile=cyc_render_nametable((uint16_t)(nt+ty*32+tx));
            int shift=((ty&2)<<1)|(tx&2);
            pal=(uint8_t)((cyc_render_nametable((uint16_t)(nt+0x3C0+(ty/4)*8+tx/4))>>shift)&3);
            row=ny&7;bit=7-(nx&7);ok=(cyc_render_line_mask(y)&8)!=0;
            if(x<8 && !(cyc_render_line_mask(y)&2))ok=0;
        }
        if(ok) {
            uint16_t a=(uint16_t)(cyc_render_line_bg_table(y)+tile*16+row);
            v=((cyc_render_chr(a)>>bit)&1)|(((cyc_render_chr(a+8)>>bit)&1)<<1);
        }
        /* A zero background pixel always uses the universal backdrop. */
        int entry=v?pal*4+v:0;
        out[y*W+x]=mm2_coop_menu_active()?mm2_coop_menu_bg_color(entry):palette[entry];
        if(captured)out[y*W+x]=s_transition_bg[y*256+x];
        s_opaque[y*W+x]=(uint8_t)(v!=0);
    }
    /* The engine interpolates at most two views: a three-panel split
     * presents its exact frames instead. */
    int split=seat>=0 && mm2_coop_view_mode()==1;
    int iv=split && mm2_coop_players()>2?-1:mm2_interpolation_background(split?seat:0,
        split?seat*256:0,W,cam,1,out,s_opaque,palette);
    if(!mm2_coop_menu_active())for(int i=f->count-1;i>=0;i--) {
        const Mm2Part *p=&f->parts[i];if(p->flags&MM2_PART_HUD)continue;
        int sx=p->rel+f->cam-cam;
        uint32_t pixels[64]={0};
        for(int y=0;y<8;y++)for(int x=0;x<8;x++) {
            int px=sx+x,py=p->y+1+y;if(py<0||py>=240)continue;
            int row=(p->attr&128)?7-y:y,bit=(p->attr&64)?x:7-x;
            uint16_t a=(uint16_t)(cyc_render_line_sprite_table(py)+p->tile*16+row);
            int v=(p->flags&MM2_PART_CHARACTER)?mm2_proto_tile_pixel(p->character_key,row,bit):
                ((cyc_render_chr(a)>>bit)&1)|(((cyc_render_chr(a+8)>>bit)&1)<<1);
            if(v) {
                uint32_t color=mm2_coop_color(p->seat,p->attr&3,v,p->flags);
                pixels[y*8+x]=color;
                if(px>=0 && px<W && !((p->attr&32)&&s_opaque[py*W+px]))out[py*W+px]=color;
            }
        }
        mm2_interpolation_part(iv,p,sx,pixels);
    }
    cyc_interpolation_overlay_begin(iv,out);
    mm2_coop_hud(out,W,240,seat);
    cyc_interpolation_overlay_end(iv,out);
}
int mm2_coop_shared_fallback(uint32_t *out,int W,int H) {
    if(!mm2_coop_enabled() || mm2_coop_view_mode() || H!=240 || W<256 || W>CYC_VIDEO_MAX_WIDTH ||
       !g_mm2_frame.valid || g_mm2_frame.stage_on!=MM2_SCENE_STAGE || !mm2_world_ready())return 0;
    /* A paused state has no freshly rasterized background. Its immutable
     * world/sprite snapshots still provide both players and their own HUDs. */
    scene(out,-1,W);return 1;
}
int mm2_coop_view(uint32_t *out,int W,int H) {
    int mode=mm2_coop_view_mode();
    if(!mm2_coop_enabled()||!mode||H!=240||!g_mm2_frame.valid||g_mm2_frame.stage_on!=MM2_SCENE_STAGE)return 0;
    if(mode==1) {
        int panels=mm2_coop_players();
        for(int seat=0;seat<panels;seat++)scene(s_panel[seat],seat,256);
        for(int y=0;y<H;y++)for(int x=0;x<W;x++) {
            int seat=x*panels/W,start=seat*W/panels,span=(seat+1)*W/panels-start;
            out[y*W+x]=s_panel[seat][y*256+(x-start)*256/span];
        }
        for(int seat=1;seat<panels;seat++)for(int y=0;y<H;y++)out[y*W+seat*W/panels]=0xFF000000;
    } else {
        int seat=mode==4?2:mode==3;scene(s_panel[seat],seat,256);
        for(int y=0;y<H;y++)for(int x=0;x<W;x++)out[y*W+x]=s_panel[seat][y*256+x*256/W];
    }
    return 1;
}
