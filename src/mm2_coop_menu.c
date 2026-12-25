/* A common native NMI wait freezes the world; inventory belongs to each seat. */
#include "mm2_coop_menu.h"
#include "mm2_coop.h"
#include "mm2_bp.h"
#include "mm2_weapons.h"
#include "mm2_proto.h"
#include "mm2_ws.h"
#include "cyc_render.h"
#include "cyc_host_extras.h"
#include "logical_input.h"
#include "mod_runtime.h"
#include "mod_function_hooks.h"
#include "mod_savestate.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MENU_ENTRY=0xC573, NMI_WAIT=0xC07F, TANK=12, NEXT=13,
       MENU_OBJECT=0x9396, MENU_PALETTE=0xD2EF, PANEL_W=96, PANEL_H=160 };
typedef struct {
    char magic[4];
    uint8_t on, active, owner, pending;
    uint8_t cursor[MM2_COOP_SEATS], page[MM2_COOP_SEATS], held[MM2_COOP_SEATS], previous[MM2_COOP_SEATS], repeat[MM2_COOP_SEATS], ready[MM2_COOP_SEATS];
    uint8_t image[MM2_COOP_SEATS][PANEL_W*PANEL_H], palette[MM2_COOP_SEATS][32];
    uint64_t opens[MM2_COOP_SEATS], selections[MM2_COOP_SEATS], tanks[MM2_COOP_SEATS];
    uint64_t capture_failures;
} Menu;
static Menu M;
static uint8_t reverse(uint8_t x) {
    x=(uint8_t)((x>>4)|(x<<4));x=(uint8_t)(((x&0xCC)>>2)|((x&0x33)<<2));
    return (uint8_t)(((x&0xAA)>>1)|((x&0x55)<<1));
}
int mm2_coop_menu_active(void) {return mm2_coop_enabled() && M.active;}
static int acquired(int id) {
    return id==0 || id==TANK || (RAM(id<=8?0x9A:0x9B)&(1u<<(id<=8?id-1:id-9)));
}
static int row(int seat) {
    int id=M.cursor[seat];
    return id==NEXT?0:M.page[seat]?id-5:id==TANK?7:id+1;
}
static int entry(int page,int row) {return !row?NEXT:page?row+5:row==7?TANK:row-1;}
static void move(int seat,int direction) {
    int next,at=row(seat),count=M.page[seat]?7:8;
    do {at=(at+direction+count)%count;next=entry(M.page[seat],at);}while(next!=NEXT&&!acquired(next));
    M.cursor[seat]=(uint8_t)next;
}
static void sound(int id) {
    int q=RAM(0x66);if(q<16){POKE((uint16_t)(0x580+q),(uint8_t)id);POKE(0x66,(uint8_t)(q+1));}
}
static uint8_t menu_chr(int tile,int offset) {
    /* _draw_menu_object_tiles copies these two 256-byte ranges into $0900
     * and $0100. Read the player's cartridge; never borrow allocated CHR. */
    if(tile>=0x90&&tile<=0x9F)return mm2_world_prg_byte(0,(uint16_t)(0x9900+(tile-0x90)*16+offset));
    if(tile>=0x10&&tile<=0x1F)return mm2_world_prg_byte(0,(uint16_t)(0x9A00+(tile-0x10)*16+offset));
    return mm2_tp_native_byte((uint16_t)(tile*16+offset));
}
static void capture_menu(void) {
    if(!mm2_world_ready()&&!mm2_world_init()){M.capture_failures++;return;}
    int stage=mm2_coop_world_stage();if(stage<0||stage>=14)stage=0;
    int bg=cyc_render_line_bg_table(80);
    CycModRegs original;cyc_mod_regs(&original);
    for(int seat=0;seat<mm2_coop_players();seat++) {
        uint8_t hp=(uint8_t)mm2_coop_read(seat,A_obj_hp),ammo[11];
        for(int i=0;i<11;i++)ammo[i]=(uint8_t)mm2_coop_read(seat,(uint16_t)(0x9C+i));
        if(!cyc_mod_isolate_begin()){M.capture_failures++;return;}
        POKE(A_obj_hp,hp);POKE(0xA7,(uint8_t)mm2_coop_read(seat,0xA7));
        for(int i=0;i<11;i++)POKE((uint16_t)(0x9C+i),ammo[i]);
        POKE(0x52,0x80);POKE(Z_scroll_x,0);POKE(0xFD,(uint8_t)row(seat));POKE(0xFE,M.page[seat]);
        CycModRegs r=original;r.a=13;
        int ok=cyc_mod_call(0xC000,&r);r.a=0;
        if(ok)ok=cyc_mod_call(MENU_PALETTE,&r);
        if(ok)ok=cyc_mod_call(MENU_OBJECT,&r);
        if(ok) {
            /* Native waits still animate the ordinary background palette.
             * Keep its current immutable PPU colors unless _open_menu
             * explicitly overrides an entry; never write the live palette. */
            for(int i=0;i<32;i++)M.palette[seat][i]=i<16?0xFF:(uint8_t)(RAM(A_palette+i)&63);
            int scroll=RAM(0x38);
            if(stage==4&&scroll>=3&&scroll<15&&scroll!=7)
                for(int i=0;i<16;i++)M.palette[seat][i]=0x0F;
            if(stage==10&&RAM(Z_boss_ai))
                for(int i=5;i<=7;i++)M.palette[seat][i]=0x0F;
            /* The retail panel is fifteen 32x32 blocks at x128,y32. Its
             * row-major tile/attribute tables remain in the original ROM. */
            int pal=mm2_world_prg_byte(13,(uint16_t)(0x961E + stage))&3;
            for(int block=0;block<15;block++) {
                int index=mm2_world_prg_byte(13,(uint16_t)(0x9570+block));
                for(int y=0;y<32;y++)for(int x=0;x<32;x++) {
                    int tile=mm2_world_prg_byte(13,(uint16_t)(0x958E + index*16+(y/8)*4+x/8));
                    int a=bg+tile*16+(y&7),bit=7-(x&7);
                    uint8_t lo=a>=0x1000?cyc_render_chr((uint16_t)a):mm2_tp_native_byte((uint16_t)a);
                    uint8_t hi=a>=0x1000?cyc_render_chr((uint16_t)(a+8)):mm2_tp_native_byte((uint16_t)(a+8));
                    int v=((lo>>bit)&1)|(((hi>>bit)&1)<<1);
                    int dx=(block%3)*32+x,dy=(block/3)*32+y;
                    M.image[seat][dy*PANEL_W+dx]=(uint8_t)(1+(v?pal*4+v:0));
                }
            }
            for(int sprite=63;sprite>=0;sprite--) {
                const uint8_t *p=mm2_bp_ram+A_oam+sprite*4;
                for(int y=0;y<8;y++)for(int x=0;x<8;x++) {
                    int dx=p[3]+x-128,dy=p[0]+1+y-32;
                    if(dx<0||dx>=PANEL_W||dy<0||dy>=PANEL_H)continue;
                    int rr=(p[2]&128)?7-y:y,bit=(p[2]&64)?x:7-x;
                    int v=((menu_chr(p[1],rr)>>bit)&1)|(((menu_chr(p[1],rr+8)>>bit)&1)<<1);
                    if(v)M.image[seat][dy*PANEL_W+dx]=(uint8_t)(1+16+(p[2]&3)*4+v);
                }
            }
            M.ready[seat]=1;
        }
        cyc_mod_isolate_end();
        if(!ok){M.capture_failures++;M.ready[seat]=0;}
    }
    cyc_mod_set_regs(&original);
}
static int menu_hook(uint16_t addr) {
    if(!mm2_coop_enabled() || cyc_mod_isolated())return 0;
    if(!M.active) {
        int owner=M.pending?M.pending-1:mm2_coop_seat();M.pending=0;
        if(!mm2_coop_menu_ready(owner))return 1;
        M.active=1;M.owner=(uint8_t)owner;M.opens[owner]++;
        for(int seat=0;seat<mm2_coop_players();seat++) {
            M.cursor[seat]=(uint8_t)mm2_coop_read(seat,Z_weapon);
            M.page[seat]=(uint8_t)(M.cursor[seat]>=6&&M.cursor[seat]<=11);
            M.previous[seat]=M.held[seat];M.repeat[seat]=0;
            mm2_weapons_clear_pending(seat);
        }
        sound(0x32);
    } else {
        int resume=0,changed=0;
        for(int seat=0;seat<mm2_coop_players();seat++) {
            uint8_t held=M.held[seat],fresh=(uint8_t)(held&~M.previous[seat]);
            int allowed=(mm2_coop_independent() || seat==M.owner) && mm2_coop_menu_ready(seat);
            if(allowed) {
                int start=(fresh&BTN_START)!=0;
                int direction=start?0:(held&BTN_UP)?-1:(held&BTN_DOWN)?1:0;
                if((held&(BTN_UP|BTN_DOWN))==(BTN_UP|BTN_DOWN))direction=0;
                if(!direction)M.repeat[seat]=0;
                else if((fresh&(BTN_UP|BTN_DOWN)) || !M.repeat[seat]) {
                    move(seat,direction);M.repeat[seat]=(fresh&(BTN_UP|BTN_DOWN))?24:8;sound(0x2F);
                } else M.repeat[seat]--;
                /* Retail Start confirms NEXT/tank/weapon. A also applies
                 * personal choices without resuming the common world. */
                if(fresh&(BTN_A|BTN_START)) {
                    if(M.cursor[seat]==NEXT) {M.page[seat]^=1;sound(0x2F);}
                    else if(M.cursor[seat]==TANK) {
                        if(mm2_coop_menu_tank(seat)){M.tanks[seat]++;changed=1;sound(0x28);}
                    } else if(mm2_coop_menu_select(seat,M.cursor[seat])) {
                        M.selections[seat]++;changed=1;sound(0x2F);
                        if(start&&seat==M.owner)resume=1;
                    }
                }
            }
            M.previous[seat]=held;
        }
        if(changed)mm2_coop_hud_capture();
        if(resume) {
            M.active=0;mm2_coop_menu_resume();sound(0x32);return 1;
        }
    }
    capture_menu();
    /* RTS into a native wait and back here. The caller's real return stays
     * below these two temporary frames, including in current-build states. */
    CycModRegs r;cyc_mod_regs(&r);
    if(r.s<4){M.active=0;mm2_coop_menu_resume();return 1;}
    uint8_t sp=(uint8_t)(r.s-4);
    unsigned waits[2]={NMI_WAIT-1,addr-1};
    for(int i=0;i<2;i++) {
        POKE((uint16_t)(0x100|(uint8_t)(sp+1+i*2)),(uint8_t)waits[i]);
        POKE((uint16_t)(0x100|(uint8_t)(sp+2+i*2)),(uint8_t)(waits[i]>>8));
    }
    r.s=sp;cyc_mod_set_regs(&r);return 1;
}
static void input(void *ctx,uint8_t buttons[2]) {
    (void)ctx;
    if(!mm2_coop_enabled())return;
    for(int seat=0;seat<mm2_coop_players();seat++) {
        uint8_t held=reverse(nes_input_seat(seat+1));
        if(!M.active && !M.pending && (held&~M.held[seat]&BTN_START) && mm2_coop_menu_ready(seat))
            M.pending=(uint8_t)(seat+1);
        M.held[seat]=held;
    }
    if(!M.active && mm2_scene_get()!=MM2_SCENE_STAGE){M.pending=0;return;}
    /* The native game owns one controller. Either seat can request its pause
     * entry without lending that seat's movement to the current anchor. */
    if(M.active)buttons[0]=buttons[1]=0;
    else if(M.pending)buttons[0]=0x10; /* host NES byte: Start */
    else buttons[0]&=(uint8_t)~0x10; /* held resume cannot reopen the native menu */
}
static void power(void *ctx) {(void)ctx;memset(&M,0,sizeof M);}
static int get(uint8_t *out,int cap) {
    if(cap<sizeof M)return -1;memcpy(M.magic,"CM04",4);M.on=(uint8_t)mm2_coop_enabled();
    memcpy(out,&M,sizeof M);return sizeof M;
}
static int valid(const uint8_t *in,int len) {
    if(!len)return !mm2_coop_enabled();if(!in || len!=sizeof M)return 0;
    Menu n;memcpy(&n,in,sizeof n);
    if(memcmp(n.magic,"CM04",4)||n.on!=mm2_coop_enabled()||n.active>1||n.owner>=mm2_coop_players()||
       n.pending>mm2_coop_players()||(n.active&&n.pending))return 0;
    for(int seat=0;seat<MM2_COOP_SEATS;seat++) {
        int id=n.cursor[seat];
        if(n.page[seat]>1||n.ready[seat]>1||id>NEXT||n.repeat[seat]>24||
           (id!=NEXT&&(n.page[seat]?(id<6||id>11):(id>5&&id!=TANK))))return 0;
        for(int i=0;i<PANEL_W*PANEL_H;i++)if(n.image[seat][i]>32)return 0;
        for(int i=0;i<32;i++)if(n.palette[seat][i]>63&&!(i<16&&n.palette[seat][i]==0xFF))return 0;
    }
    return 1;
}
static int set(const uint8_t *in,int len) {
    if(!valid(in,len))return 0;if(len)memcpy(&M,in,sizeof M);else memset(&M,0,sizeof M);return 1;
}
void mm2_coop_menu_register(void) {
    if(!nes_mod_register_function_entry_plugin("mm2.coop.menu",MENU_ENTRY,menu_hook)) {
        fputs("Co-op menu registration failed\n",stderr);exit(1);
    }
    nes_mod_set_function_hook_enabled("mm2.coop.menu",mm2_coop_enabled());
    nes_mod_register_savestate_hook("mm2.coop.menu",get,set);
    nes_mod_register_savestate_validator("mm2.coop.menu",valid);
}
const CycHostExtras *mm2_coop_menu_extras(void) {
    static const CycHostExtras e={.power_on=power,.input=input};return &e;
}
int mm2_coop_menu_json(char *out,int cap) {
    return snprintf(out,cap,"\"coop_menu\":{\"active\":%d,\"owner\":%d,\"pending\":%d,\"cursor\":[%d,%d],\"page\":[%d,%d],\"tanks\":%d,\"capture_failures\":%llu,\"opens\":[%llu,%llu],\"uses\":[%llu,%llu],\"selections\":[%llu,%llu]}",
        mm2_coop_menu_active(),M.owner,M.pending,M.cursor[0],M.cursor[1],M.page[0],M.page[1],mm2_coop_read(M.owner,0xA7),(unsigned long long)M.capture_failures,
        (unsigned long long)M.opens[0],(unsigned long long)M.opens[1],
        (unsigned long long)M.tanks[0],(unsigned long long)M.tanks[1],
        (unsigned long long)M.selections[0],(unsigned long long)M.selections[1]);
}

/* Presentation only: the original ROM/OAM result was captured by menu_hook.
 * Each independent scene supplies its own immutable personal panel. */
uint32_t mm2_coop_menu_bg_color(int entry) {
    if(mm2_coop_menu_active()&&M.ready[M.owner]&&M.palette[M.owner][entry&15]!=0xFF)
        return cyc_render_color_value(M.palette[M.owner][entry&15]);
    return cyc_render_color(entry);
}
void mm2_coop_menu_draw(uint32_t *out,int W,int H,int own) {
    if(!mm2_coop_menu_active())return;
    int seat=own<0?M.owner:own;
    if(seat<0||seat>=mm2_coop_players()||!M.ready[seat])return;
    int left=(W-256)/2+128;
    for(int y=0;y<PANEL_H;y++)for(int x=0;x<PANEL_W;x++) {
        int dx=left+x,dy=32+y;
        if(dx<0||dx>=W||dy>=H)continue;
        int index=M.image[seat][y*PANEL_W+x];
        if(index)out[dy*W+dx]=index<=16?mm2_coop_menu_bg_color(index-1):cyc_render_color_value(M.palette[seat][index-1]);
    }
    /* Page two's shared life count keeps a character-specific portrait. */
    int x=left+24,y=161;
    if(M.page[seat] && mm2_proto_available() && mm2_coop_character(seat) && x>0 && x+16<=W && y+16<=H)
        mm2_char_life_icon(mm2_coop_character(seat),out,W,H,x,y,out[y*W+x-1]);
}
