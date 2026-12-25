/* Time Stopper has one native world effect and one personal ammo owner. */
#include "mm2_coop_weapons.h"
#include "mm2_coop.h"
#include "mm2_bp.h"
#include "mod_runtime.h"
#include "mod_savestate.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef struct {
    char magic[4];uint8_t on,owner,reserved,frozen,initial_timer,clear;
    uint64_t activations[MM2_COOP_SEATS],depletions[MM2_COOP_SEATS];
    uint64_t rides[MM2_COOP_SEATS][MM2_COOP_SEATS];
} Stopper;
static Stopper T;
static int exists(void) {return RAM(A_obj_ptr+2)==0x37 && (RAM(A_obj_flag+2)&OBJ_EXISTS);}
int mm2_coop_stop_owner(void) {return T.owner?(int)T.owner-1:-1;}
int mm2_coop_stop_blocks(void) {
    int flags=RAM(Z_time_stopper);
    if(!mm2_coop_enabled())return flags!=0;
    return (flags&6) || (flags && (!T.owner || T.owner==mm2_coop_seat()+1));
}
void mm2_coop_stop_request(unsigned mask) {
    if(!mm2_coop_enabled())return;
    /* The lowest requesting seat reserves the single native stopper. */
    int reserved=0;
    for(int seat=0;seat<MM2_COOP_SEATS && !reserved;seat++)if(mask&(1u<<seat))reserved=seat+1;
    T.reserved=(uint8_t)(T.owner?T.owner:reserved);
}
void mm2_coop_stop_controller(void) {
    if(!mm2_coop_enabled() || RAM(Z_weapon)!=6)return;
    int seat=mm2_coop_seat();
    if((T.owner && T.owner!=seat+1) || (!T.owner && T.reserved!=seat+1))
        POKE(Z_joy_new,(uint8_t)(RAM(Z_joy_new)&~BTN_B));
}
void mm2_coop_stop_observe(int projectile) {
    if(!mm2_coop_enabled())return;int seat=mm2_coop_seat();
    if(!T.owner && exists() && T.reserved==seat+1) {
        T.owner=(uint8_t)(seat+1);T.initial_timer=1;T.clear=0;T.activations[seat]++;
    }
    if(T.owner!=seat+1)return;
    if(projectile) {
        if(!exists()) {T.depletions[seat]++;mm2_coop_stop_cancel(seat);}
        else T.frozen=(uint8_t)(RAM(Z_time_stopper)&1);
    }
}
void mm2_coop_stop_restore(void) {
    if(!mm2_coop_enabled() || cyc_mod_isolated())return;int flags=RAM(Z_time_stopper);
    if(T.owner && flags==1)T.frozen=1; /* native anchor trajectory ran since the last projection */
    /* Native scripted player locks stay authoritative. */
    if(!(flags&6) && (T.owner || T.clear)) {
        POKE(Z_time_stopper,(uint8_t)((flags&~1)|(T.owner?T.frozen:0)));
    }
    if(T.initial_timer){POKE(0x5A6,1);T.initial_timer=0;}
}
void mm2_coop_stop_cancel(int seat) {
    if(T.owner!=seat+1)return;
    T.owner=T.reserved=T.frozen=T.initial_timer=0;T.clear=1;mm2_coop_stop_restore();
}
void mm2_coop_stop_tick(void) {
    if(!mm2_coop_enabled())return;
    if(!T.owner){mm2_coop_stop_restore();return;}int seat=T.owner-1;
    if(mm2_coop_read(seat,A_obj_ptr+2)!=0x37 || !(mm2_coop_read(seat,A_obj_flag+2)&OBJ_EXISTS)) {
        T.depletions[seat]++;mm2_coop_stop_cancel(seat);
    } else if(RAM(Z_time_stopper)==1)T.frozen=1;
}
void mm2_coop_weapons_reset(void) {memset(&T,0,sizeof T);}
void mm2_coop_item_stood(int rider,int owner) {
    if(rider>=0 && rider<MM2_COOP_SEATS && owner>=0 && owner<MM2_COOP_SEATS)T.rides[rider][owner]++;
}
static int get(uint8_t *out,int cap) {
    if(cap<sizeof T)return -1;memcpy(T.magic,"CW02",4);T.on=(uint8_t)mm2_coop_enabled();memcpy(out,&T,sizeof T);return sizeof T;
}
static int valid(const uint8_t *in,int len) {
    if(!len)return !mm2_coop_enabled();if(!in || len!=sizeof T)return 0;Stopper n;memcpy(&n,in,sizeof n);
    return !memcmp(n.magic,"CW02",4) && n.on==mm2_coop_enabled() && n.owner<=mm2_coop_players() && n.reserved<=mm2_coop_players() &&
        n.frozen<=1 && n.initial_timer<=1 && n.clear<=1 && (n.owner || (!n.frozen && !n.initial_timer));
}
static int set(const uint8_t *in,int len) {
    if(!valid(in,len))return 0;if(len)memcpy(&T,in,sizeof T);else memset(&T,0,sizeof T);return 1;
}
void mm2_coop_weapons_register(void) {
    nes_mod_register_savestate_hook("mm2.coop.weapons",get,set);
    nes_mod_register_savestate_validator("mm2.coop.weapons",valid);
}
int mm2_coop_weapons_json(char *out,int cap) {
    int n=snprintf(out,cap,"\"coop_weapons\":{\"stop_owner\":%d,\"reserved\":%d,\"freeze\":%d,\"native_flags\":%d,\"boss_timer\":%d,\"activations\":[%llu,%llu],\"depletions\":[%llu,%llu],\"energy\":[%d,%d],\"rides\":[[%llu,%llu],[%llu,%llu]],\"platforms\":[",
        mm2_coop_stop_owner(),T.reserved,T.frozen,RAM(Z_time_stopper),RAM(0x5A6),
        (unsigned long long)T.activations[0],(unsigned long long)T.activations[1],
        (unsigned long long)T.depletions[0],(unsigned long long)T.depletions[1],mm2_coop_read(0,0xA1),mm2_coop_read(1,0xA1),
        (unsigned long long)T.rides[0][0],(unsigned long long)T.rides[0][1],
        (unsigned long long)T.rides[1][0],(unsigned long long)T.rides[1][1]);
    for(int seat=0;seat<mm2_coop_players();seat++) {
        n+=snprintf(out+n,cap-n,"%s[",seat?",":"");
        for(int slot=2;slot<=4;slot++)n+=snprintf(out+n,cap-n,"%s[%d,%d,%d,%d,%d,%d,%d]",slot>2?",":"",
            mm2_coop_read(seat,(uint16_t)(A_obj_ptr+slot)),mm2_coop_read(seat,(uint16_t)(A_obj_flag+slot)),
            (mm2_coop_read(seat,(uint16_t)(A_obj_screen+slot))<<8)|mm2_coop_read(seat,(uint16_t)(A_obj_x+slot)),
            mm2_coop_read(seat,(uint16_t)(A_obj_y+slot)),mm2_coop_read(seat,(uint16_t)(A_obj_temp+slot)),
            mm2_coop_read(seat,(uint16_t)(0x59E + slot)),mm2_coop_read(seat,(uint16_t)(0x5A1+slot)));
        n+=snprintf(out+n,cap-n,"]");
    }
    return n+snprintf(out+n,cap-n,"]}");
}
