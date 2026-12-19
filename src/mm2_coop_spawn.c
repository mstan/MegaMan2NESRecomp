/* Authored world actors have one identity across the local cameras. */
#include "mm2_coop_spawn.h"
#include "mm2_coop.h"
#include "mm2_coop_overflow.h"
#include "mm2_proto.h"
#include "mm2_ws.h"
#include "mod_savestate.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    unsigned char seen[2][256];
    unsigned char stage, valid;
    unsigned short full_caller;
    unsigned char full_type;
    unsigned char rect_count;
    Mm2SimRect rect[MM2_COOP_SEATS];
    unsigned long long created, retired, deferred, failed;
} Spawn;
static Spawn S;

static int position(int slot) {
    return (RAM(RAM_aobject_screen+slot)<<8)|RAM(RAM_aobject_xcoord+slot);
}
static int compute_rects(Mm2SimRect out[MM2_COOP_SEATS]) {
    if(!mm2_coop_enabled())return 0;
    int any=0;for(int seat=0;seat<mm2_coop_players();seat++)any|=mm2_coop_view_present(seat);
    if(!any)return 0;
    int left=RAM(RAM_zstart_scrolling_mapset)*256;
    int right=(RAM(RAM_zend_scrolling_mapset)+1)*256;
    if(right<=left)return 0;
    int cam=camera16(),n=0;
    if(!mm2_coop_independent()) {
        int width=mm2_coop_simulation_width();
        int x=mm2_coop_shared_left(cam,width,left,right);
        out[0].left=x<left?left:x;
        out[0].right=x+width-1<right?x+width-1:right-1;
        return out[0].right>=out[0].left?1:0;
    }
    for(int seat=0;seat<mm2_coop_players();seat++) {
        if(!mm2_coop_view_present(seat))continue;
        int x=mm2_coop_render_x(seat,cam,RAM(RAM_zscroll_direction))-128;
        if(x<left)x=left;if(x>right-256)x=right-256;
        out[n].left=x;out[n].right=x+255;n++;
    }
    return n;
}
int mm2_coop_sim_rects(Mm2SimRect out[MM2_COOP_SEATS]) {
    if(!mm2_coop_enabled())return 0;
    if(!S.valid)return compute_rects(out);
    memcpy(out,S.rect,sizeof S.rect);return S.rect_count;
}
static int contains(const Mm2SimRect *r,int n,int x) {
    for(int i=0;i<n;i++)if(x>=r[i].left&&x<=r[i].right)return 1;
    return 0;
}
int mm2_coop_sim_contains(int x) {
    Mm2SimRect r[MM2_COOP_SEATS];int n=mm2_coop_sim_rects(r);return contains(r,n,x);
}
int mm2_coop_sim_camera(int x,int fallback) {
    Mm2SimRect r[MM2_COOP_SEATS];int n=mm2_coop_sim_rects(r),best=0x7fffffff,result=fallback;
    int seat=mm2_coop_seat();
    int target=mm2_coop_render_x(seat,camera16(),RAM(RAM_zscroll_direction));
    for(int i=0;i<n;i++)if(x>=r[i].left&&x<=r[i].right) {
        int d=target-(r[i].left+r[i].right)/2;if(d<0)d=-d;
        if(d<best){best=d;result=r[i].left;}
    }
    return result;
}
void mm2_coop_spawn_reset(void) {memset(&S,0,sizeof S);mm2_coop_overflow_reset();}

static int entry(int kind,int idx) {
    int stage=mm2_coop_world_stage(),base=kind?0xBA00:0xB600;
    int sc=mm2_world_bank_byte(stage,(unsigned short)(base+idx));
    int x=mm2_world_bank_byte(stage,(unsigned short)(base+(kind?0x40:0x100)+idx));
    return sc==255?-1:(sc<<8)|x;
}
static unsigned generator_targets(int type,int idx) {
    int left,right;
    if(type!=0x1E && type!=0x37 && type!=0x47)return MM2_SPAWN_ALL;
    if(!mm2_generator_bounds(mm2_coop_world_stage(),type,idx,&left,&right))return MM2_SPAWN_ALL;
    unsigned mask=0;
    for(int seat=0;seat<mm2_coop_players();seat++) {
        if(!mm2_coop_view_present(seat))continue;
        int x=mm2_coop_render_x(seat,camera16(),RAM(RAM_zscroll_direction))-128;
        int lo=RAM(RAM_zstart_scrolling_mapset)*256,hi=RAM(RAM_zend_scrolling_mapset)*256;
        if(x<lo)x=lo;if(x>hi)x=hi;
        if(x>left && x+255<right)mask|=1u<<seat;
    }
    return mask;
}
unsigned mm2_coop_spawn_targets(int slot) {
    if(slot<16 || slot>=32)return MM2_SPAWN_ALL;
    int idx=RAM(0x100+slot-16);
    if(idx==255)return MM2_SPAWN_ALL;
    return generator_targets(RAM(RAM_aobject_pointer+slot),idx);
}
static void retire(int slot) {
    int j=slot-16,enemy=RAM(0x100+j),item=RAM(0x130+j);
    POKE(RAM_aobject_flag+slot,(unsigned char)(RAM(RAM_aobject_flag+slot)>>1));
    POKE(0x160+j,0);POKE(0x170+j,0);
    if(enemy!=255)POKE(0x100+j,255);
    else if(item!=255) {
        POKE(0x130+j,255);
        int index=RAM(0x120+j);
        if(index<64)POKE(0x140+index,RAM(0x6C0+slot));
    }
    S.retired++;
}
/* Generation is the original ROM routine. Only its object metadata/parallel
 * arrays are committed: CPU, stack, camera, banks and clocks stay outside it. */
static int generate(int kind,int idx) {
    if(!cyc_mod_isolate_begin())return 0;
    CycModRegs r;cyc_mod_regs(&r);r.a=RAM(RAM_zcurrent_stage)&7;
    int ok=cyc_mod_call(0xC000,&r);r.y=(unsigned char)idx;
    if(ok)ok=cyc_mod_call(kind?0xD7CC:0xD753,&r);
    unsigned char result[2048];if(ok)memcpy(result,mm2_ram,sizeof result);
    cyc_mod_isolate_end();
    if(!ok)return 0;
    int made=0;
    for(int slot=16;slot<32;slot++) {
        int j=slot-16;
        /* Isolated native generation has no presentation callbacks. Clear
         * reused pickup ownership only when committing a new live actor. */
        if(!(RAM(RAM_aobject_flag+slot)&128) && (result[RAM_aobject_flag+slot]&128))mm2_proto_forget_drop(slot);
        if(result[(kind?0x130:0x100)+j]==idx && (result[RAM_aobject_flag+slot]&128))made=1;
        for(int base=0x100;base<=0x130;base+=0x10)POKE(base+j,result[base+j]);
        for(int base=0x400;base<=0x6E0;base+=0x20) {
            if(base>=0x500&&base<0x600)continue;
            POKE(base+slot,result[base+slot]);
        }
    }
    return made;
}
int mm2_coop_spawn_find(void) {
    if(!mm2_coop_enabled() || cyc_mod_isolated())return 0;
    /* Scene scripts alter the anchor's room coordinate before moving the
     * camera. Their original find call is suppressed until the handoff ends. */
    if(RAM(RAM_zscroll_direction) || mm2_coop_scene_active())return 1;
    if(!mm2_world_ready()&&!mm2_world_init()) {S.failed++;return 1;}
    int stage=mm2_coop_world_stage();
    if(!S.valid||S.stage!=stage) {mm2_coop_spawn_reset();S.valid=1;S.stage=(unsigned char)stage;}
    Mm2SimRect rect[MM2_COOP_SEATS]={{0}};int n=compute_rects(rect);
    memcpy(S.rect,rect,sizeof rect);S.rect_count=(unsigned char)n;
    mm2_coop_overflow_sync();
    unsigned char alive[2][256]={{0}};
    int free=0;
    for(int slot=16;slot<32;slot++) {
        if((RAM(RAM_aobject_flag+slot)&128)&&
           (!contains(rect,n,position(slot)) || !mm2_coop_spawn_targets(slot)))retire(slot);
        if(!(RAM(RAM_aobject_flag+slot)&128)) {
            /* One-shot handlers may clear existence without clearing their
             * native table tag. The authored latch owns rearming here; stale
             * free-slot tags must not masquerade as a live duplicate. */
            int j=slot-16;POKE(0x100+j,255);POKE(0x130+j,255);
            POKE(0x160+j,0);POKE(0x170+j,0);free++;continue;
        }
        int j=slot-16,e=RAM(0x100+j),i=RAM(0x130+j);
        if(e!=255)alive[0][e]=1;
        if(i!=255)alive[1][i]=1;
    }
    for(int kind=0;kind<2;kind++)for(int idx=0;idx<(kind?64:256);idx++) {
        int p=entry(kind,idx);if(p<0)break;
        if(!kind && mm2_game_skip_enemy(stage,idx))continue;
        if(!contains(rect,n,p)) {S.seen[kind][idx]=0;continue;}
        if(alive[kind][idx]) {S.seen[kind][idx]=1;continue;}
        if(S.seen[kind][idx] || (kind&&!RAM(0x140+idx)))continue;
        /* A rooster generator can create a child on its first turn. Leave
         * its entry pending until a player is past the approach marker. */
        if(!kind && mm2_world_bank_byte(stage,(uint16_t)(0xB900+idx))==0x1E &&
           !generator_targets(0x1E,idx))continue;
        /* A full pool never consumes an authored record. Retry while visible;
         * qualification must establish whether capacity needs expanding. */
        if(!free) {S.deferred++;continue;}
        if(generate(kind,idx)) {S.seen[kind][idx]=1;S.created++;free--;}
        else S.failed++;
    }
    return 1;
}
int mm2_coop_spawn_json(char *out,int cap) {
    Mm2SimRect r[MM2_COOP_SEATS]={{0}};int n=mm2_coop_sim_rects(r);
    return snprintf(out,cap,"\"coop_spawn\":{\"rects\":[[%d,%d],[%d,%d],[%d,%d]],\"count\":%d,\"created\":%llu,\"retired\":%llu,\"deferred\":%llu,\"failed\":%llu,\"full_caller\":%u,\"full_type\":%u}",
        r[0].left,r[0].right,r[1].left,r[1].right,r[2].left,r[2].right,n,S.created,S.retired,S.deferred,S.failed,S.full_caller,S.full_type);
}
void mm2_coop_spawn_full(unsigned short caller,unsigned char type) {S.full_caller=caller;S.full_type=type;}
static int save(unsigned char *out,int cap) {if(cap<sizeof S)return -1;memcpy(out,&S,sizeof S);return sizeof S;}
static int valid(const unsigned char *in,int len) {
    if(len!=sizeof S||!in)return 0;
    Spawn state;memcpy(&state,in,sizeof state);
    if(state.valid>1||state.rect_count>MM2_COOP_SEATS)return 0;
    for(int i=0;i<state.rect_count;i++)if(state.rect[i].left<0 || state.rect[i].right>65535 ||
        state.rect[i].left>state.rect[i].right)return 0;
    return 1;
}
static int load(const unsigned char *in,int len) {if(!len){mm2_coop_spawn_reset();return 1;}if(!valid(in,len))return 0;memcpy(&S,in,sizeof S);return 1;}
void mm2_coop_spawn_register(void) {
    mm2_coop_overflow_register();
    nes_mod_register_savestate_hook("mm2.coop.spawn",save,load);
    nes_mod_register_savestate_validator("mm2.coop.spawn",valid);
}
