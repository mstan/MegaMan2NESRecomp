/* Simultaneous players share one native world; only player-owned RAM is projected. */
#include "mm2_coop.h"
#include "mm2_net.h"
#include "mm2_coop_menu.h"
#include "mm2_coop_weapons.h"
#include "mm2_coop_overflow.h"
#include "mm2_coop_spawn.h"
#include "mm2_bp.h"
#include "mm2_proto.h"
#include "mm2_ws.h"
#include "mm2_weapons.h"
#include "cyc_host_extras.h"
#include "logical_input.h"
#include "mod_runtime.h"
#include "mod_savestate.h"
#include "mod_function_hooks.h"
#include "cyc_render.h"
#include "cyc_video.h"
#include "cyc_ring.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_PERSONAL = 768, NATIVE_DEATH = 0xC10B, NATIVE_EXPLOSION = 0xC393, CHECKPOINT_MAPSETS = 0xBB06,
       CONTACT_ENEMY=0xE55A, CONTACT_BOSS=0xA52D, WEAPON_ENEMY=0xE5EC, WEAPON_BOSS=0xA59D, PICKUP=0x82D5 };
enum { TELE_NONE, TELE_OUT, TELE_HIDDEN, TELE_IN, TELE_OPEN };
typedef struct {
    uint8_t ram[MAX_PERSONAL], held, previous;
    uint8_t chr[256];
    uint8_t dead, blast, ticks, cause;
    uint8_t teleport, arrival_heal, arrival_status, arrival_ladder, arrival_pointer;
    int16_t beam_y, beam_floor;
} Player;
typedef struct {
    char magic[4];
    uint8_t initialized, stage, current, pad,simulation;
    uint8_t roster, anchor, wiping, restarting, checkpoint, revive_pending, transport, arrive_pending;
    uint8_t ai_active,ai_seat,ai_z2d,ai_depth;
    uint8_t scene_active, tank_mode, tanks_initialized;
    uint8_t learner_rescue, learner_mode, learner_away[MM2_COOP_SEATS];
    uint8_t follow,waiting,wait_mode,exit_direction[MM2_COOP_SEATS],exit_screen[MM2_COOP_SEATS],exit_out[MM2_COOP_SEATS],exit_y[MM2_COOP_SEATS];
    uint8_t ai_stack[33];
    uint8_t withdrawn,select_hold[MM2_COOP_SEATS],select_armed[MM2_COOP_SEATS],select_previous[MM2_COOP_SEATS],exit_ready;
    Player players[MM2_COOP_SEATS];
    uint64_t updates, failures;
    uint64_t deaths[MM2_COOP_SEATS], revivals[MM2_COOP_SEATS], handoffs, wipes;
    uint64_t contacts[MM2_COOP_SEATS], hits[MM2_COOP_SEATS], pickups[MM2_COOP_SEATS], kills[MM2_COOP_SEATS];
    uint64_t arrivals[MM2_COOP_SEATS];
    uint64_t withdrawals[MM2_COOP_SEATS],rejoins[MM2_COOP_SEATS];
} Coop;
static Coop C;
static int s_on, s_inside, s_player_call;
static unsigned s_item_contacts;
static int s_view,s_independent;
/* Active seats (2 or 3) and each seat's character. Seats past s_players
 * stay zeroed and never take part. */
static int s_players=2;
static uint8_t s_chars[MM2_COOP_SEATS]={MM2_CHAR_MEGAMAN,MM2_CHAR_PROTOMAN,MM2_CHAR_BASS};
static int s_wait_both;
static int s_separate_etanks=1;
/* Learner seats (bit 1: player two, bit 2: player three). Player one always
 * plays normally and leads. */
static unsigned s_learners;
static int s_learner_health;
static uint16_t s_addr[MAX_PERSONAL];
static int s_count;
static uint16_t s_stand_triggers;
static uint16_t s_index[2048];
/* Bounded QA preconditions for personal RAM, like the host's scheduled POKE. */
static struct {uint32_t frame;uint16_t addr;uint8_t seat,value;} s_test_pokes[32];
static int s_test_poke_count;
typedef struct {const char *id;int enabled;} HookSetting;
static HookSetting *s_hook_settings;
static int s_hook_capacity;
uint8_t mm2_world_prg_byte(int bank, unsigned short addr);
bool mm2_world_init(void);
bool mm2_world_ready(void);
void mm2_ws_precompose(void);
static void change_anchor(int next);
static void scene_camera(int cam);
static int section_exit(int direction,int screen);
static int wait_for_partner(int seat,int direction,int *winner);
static void finish_wait(int seat);
static void follow_partner(void);
static int participant(int seat);
static void run_partner(int other,const CycModRegs *native,int *lead_out,int *winner_out,uint8_t *scroll_out);
static bool option(void *ctx,const char *name,const char *value);

static int seats(void) {return s_players;}
static unsigned seat_mask(void) {return (1u<<s_players)-1;}
static int view_width(void) {return s_view==1?256*s_players:256;}
static unsigned learner_mask(void) {return s_on?(s_learners&seat_mask()&~1u):0;}
static int learner_seat(int seat) {return seat>=0 && seat<MM2_COOP_SEATS && (learner_mask()&(1u<<seat))!=0;}
/* Seats that play normally: they keep health, lead rooms and hold the
 * anchor. Learners ride along with them. */
static int leaders(void) {int n=0;for(int seat=0;seat<seats();seat++)n+=!learner_seat(seat);return n;}
int mm2_coop_players(void) {return s_players;}
int mm2_character_parse(const char *name) {
    if(!name)return -1;
    if(!strcmp(name,"megaman"))return MM2_CHAR_MEGAMAN;
    if(!strcmp(name,"protoman"))return MM2_CHAR_PROTOMAN;
    if(!strcmp(name,"bass"))return MM2_CHAR_BASS;
    return -1;
}
const char *mm2_character_name(int character) {
    return character==MM2_CHAR_PROTOMAN?"PROTO MAN":character==MM2_CHAR_BASS?"BASS":"MEGA MAN";
}
int mm2_coop_second_character(const char *name,int first) {
    int character=mm2_character_parse(name);
    return character>=0?character:first==MM2_CHAR_PROTOMAN?MM2_CHAR_MEGAMAN:MM2_CHAR_PROTOMAN;
}
/* One byte for netplay settings and savestates: three base-3 characters
 * plus the seat count. */
int mm2_coop_pack_roster(int players,int p1,int p2,int p3) {
    int c[3]={p1,p2,p3};
    for(int i=0;i<3;i++)if(c[i]<0 || c[i]>=MM2_CHARACTERS)c[i]=MM2_CHAR_MEGAMAN;
    return c[0]+c[1]*3+c[2]*9+(players>=3?27:0);
}
static int packed_roster(void) {return mm2_coop_pack_roster(s_players,s_chars[0],s_chars[1],s_chars[2]);}
static void unpack_roster(int roster) {
    if(roster<0 || roster>=54)return;
    s_chars[0]=(uint8_t)(roster%3);s_chars[1]=(uint8_t)(roster/3%3);s_chars[2]=(uint8_t)(roster/9%3);
    s_players=2+roster/27;
}
void mm2_coop_configure_roster(int players,const uint8_t chars[MM2_COOP_SEATS]) {
    if(mm2_net_locked())return;
    s_players=players>=3?3:2;
    for(int i=0;i<MM2_COOP_SEATS;i++)s_chars[i]=(uint8_t)(chars[i]<MM2_CHARACTERS?chars[i]:MM2_CHAR_MEGAMAN);
}

int mm2_coop_enabled(void) { return s_on; }
int mm2_coop_learner(void) { return learner_mask()!=0; }
int mm2_coop_learners(void) { return (int)learner_mask(); }
int mm2_coop_learner_seat(int seat) { return learner_seat(seat); }
int mm2_coop_learner_health(void) { return !mm2_coop_learner() || s_learner_health; }
int mm2_coop_show_health(int seat) { return !learner_seat(seat) || s_learner_health; }
void mm2_coop_set_learner(unsigned seats_mask,int show_health) {
    if(mm2_net_locked())return;
    s_learners=seats_mask&6u;s_learner_health=show_health!=0;
    /* A learner never holds the anchor; player one is never a learner. */
    if(C.initialized && learner_seat(C.anchor))change_anchor(0);
}
int mm2_coop_seat(void) { return s_on ? C.current : 0; }
int mm2_coop_world_stage(void) {return s_on && C.initialized && C.scene_active?C.stage:RAM(Z_stage);}
int mm2_coop_scene_active(void) {return s_on && C.scene_active;}
int mm2_coop_character(int seat) { return seat>=0 && seat<MM2_COOP_SEATS?s_chars[seat]:MM2_CHAR_MEGAMAN; }
int mm2_coop_view_present(int seat) {
    if(!s_on || !C.initialized || seat<0 || seat>=seats())return 0;
    const Player *p=&C.players[seat];
    if(p->dead || p->teleport==TELE_HIDDEN)return 0;
    if(p->teleport==TELE_OUT || p->teleport==TELE_IN || p->teleport==TELE_OPEN)return 1;
    return !((C.transport|C.withdrawn)&(1u<<seat)) && (mm2_coop_read(seat,A_obj_flag)&OBJ_EXISTS)!=0;
}
int mm2_coop_camera_seat(int seat) {
    if(C.initialized && C.wiping)return C.anchor;
    const Player *p=&C.players[seat];
    int absent=p->dead || ((C.transport&(1u<<seat)) && (p->teleport==TELE_NONE || p->teleport==TELE_HIDDEN));
    if(!C.initialized || !absent)return seat;
    /* An absent seat watches the anchor, else the first living partner. */
    if(C.anchor!=seat && C.anchor<seats() && !C.players[C.anchor].dead)return C.anchor;
    for(int other=0;other<seats();other++)if(other!=seat && !C.players[other].dead)return other;
    return seat;
}
static int personal(const Player *p,int addr) {return p->ram[s_index[addr]-1];}
static void personal_set(Player *p,int addr,int value) {p->ram[s_index[addr]-1]=(uint8_t)value;}
int mm2_coop_render_x(int seat,int camera,int direction) {
    int x=(mm2_coop_read(seat,A_obj_screen)<<8)|mm2_coop_read(seat,A_obj_x);
    /* Horizontal door scripts bump the body's screen before scrolling, then
     * let its low X wrap into that screen. Match its native OAM column. */
    if(s_on && C.initialized && (seat==C.anchor || (C.follow&(1u<<seat))) && direction && !(direction&1))
        x=camera+((x-camera)&255);
    return x;
}
int mm2_coop_shared_left(int fallback,int width,int left,int right) {
    if(!s_on || s_independent || !C.initialized || leaders()<2)return fallback;
    int total=0,weight=0,cam=(RAM(Z_screen_id)<<8)|RAM(Z_scroll_x);
    for(int seat=0;seat<seats();seat++) {
        Player *p=&C.players[seat];if(learner_seat(seat) || p->dead || p->teleport==TELE_HIDDEN)continue;
        int w=256;
        if(p->teleport==TELE_IN || p->teleport==TELE_OUT) {
            int y=p->beam_y;if(y<0)y=0;
            w=p->beam_floor>0?y*256/p->beam_floor:0;if(w>256)w=256;
        } else if(p->teleport==TELE_NONE && (C.transport&(1u<<seat)))continue;
        int x=mm2_coop_render_x(seat,cam,RAM(Z_scroll_dir));
        total+=x*w;weight+=w;
    }
    if(!weight)return fallback;
    int view=total/weight-width/2;
    if(right-left<width)return left+(right-left-width)/2;
    if(view<left)view=left;if(view>right-width)view=right-width;return view;
}
static int personal_field(int addr) {return addr!=0xA7 || s_separate_etanks;}
static void addresses(void) {
    if (s_count) return;
    /* Named player fields only: camera, RNG, stage, checkpoints, unlocks,
     * lives stay shared. E-tanks are projected only in separate-stock mode. */
    static const uint8_t zp[] = {0x23,0x25,0x27,0x2C,0x30,0x31,0x35,0x36,
        0x3B,0x3C,0x3D,0x3E,0x3F,0x40,0x42,0x43,0x44,0x45,0x46,0x4B,
        0x4F,0x50,0x9C,0x9D,0x9E,0x9F,0xA0,0xA1,0xA2,0xA3,0xA4,0xA5,0xA6,
        0xA7,0xA9,0xAB,0xAC,0xAD,0xAF,0xF9,0xFB};
    for (int i=0;i<sizeof zp;i++) s_addr[s_count++]=zp[i];
    for (int base=0x400;base<=0x6E0;base+=0x20) {
        if (base>=0x500 && base<0x600) continue;
        for (int slot=0;slot<16;slot++) if(slot!=1) s_addr[s_count++]=(uint16_t)(base+slot);
    }
    for (int a=0x590;a<0x5A6;a++) s_addr[s_count++]=(uint16_t)a;
    for (int a=A_palette+0x11;a<A_palette+0x14;a++) s_addr[s_count++]=(uint16_t)a;
    /* In ordinary controls $39 is the underwater bubble timer. Scrolling
     * owns the same scratch byte only while personal controllers are stopped. */
    s_addr[s_count++]=0x39;
    for(int i=0;i<s_count;i++)s_index[s_addr[i]]=(uint16_t)(i+1);
}
int mm2_coop_read(int seat,uint16_t addr) {
    if(addr>=2048 || seat<0 || seat>=MM2_COOP_SEATS)return 0;
    int i=s_index[addr];return C.initialized && i && personal_field(addr)?C.players[seat].ram[i-1]:RAM(addr);
}
int mm2_coop_native_chr(uint16_t addr,uint8_t value) {
    if(!s_on || addr<0x900 || addr>=0xA00)return 0;
    C.players[C.current].chr[addr-0x900]=value;
    return C.current!=C.anchor;
}
uint32_t mm2_coop_color(int seat,int palette,int index,int flags) {
    int weapon=mm2_coop_read(seat,Z_weapon),character=mm2_proto_available()?mm2_coop_character(seat):MM2_CHAR_MEGAMAN;
    if(flags&MM2_PART_PICKUP)return mm2_char_pickup_color((flags&MM2_PART_PORTRAIT)?character:MM2_CHAR_MEGAMAN,index,weapon,
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x11)),
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x12)),
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x13)));
    if(flags&MM2_PART_PORTRAIT)return mm2_char_head_color(character,palette,index,weapon,mm2_charge_counter_for(seat),
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x11)),
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x12)),
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x13)));
    if(flags&16)return mm2_char_effect_color(character,palette,index);
    if(flags&8)return mm2_char_color_values(character,palette,index,weapon,mm2_charge_counter_for(seat),
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x11)),
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x12)),
        cyc_render_color_value((uint8_t)mm2_coop_read(seat,A_palette+0x13)));
    if(palette==0 && index) return cyc_render_color_value((uint8_t)mm2_coop_read(seat,(uint16_t)(A_palette+0x10+index)));
    return cyc_render_color(16+palette*4+index);
}
int mm2_coop_view_mode(void) {return s_view;}
int mm2_coop_independent(void) {return s_independent;}
int mm2_coop_roster(void) {return packed_roster();}
int mm2_coop_wait_both(void) {return s_wait_both && !mm2_coop_learner();}
int mm2_coop_separate_etanks(void) {return s_separate_etanks;}
int mm2_coop_simulation_width(void) {return s_independent?256:mm2_net_simulation_width(cyc_video_width());}
void mm2_coop_configure(int enabled,int independent,int roster,int view,int wait_both,int separate_etanks) {
    if(mm2_net_locked())return;
    s_independent=independent!=0;unpack_roster(roster);s_view=view>=0&&view<=4?view:0;s_wait_both=wait_both!=0;s_separate_etanks=separate_etanks!=0;
    if(s_view==4 && s_players<3)s_view=2;
    if(s_independent&&!s_view)s_view=1;
    option(NULL,"--coop",enabled?"on":"off");
    if(s_on&&s_view)cyc_video_request_width(view_width());
}
static void capture(Player *p) {
    for (int i=0;i<s_count;i++) if(personal_field(s_addr[i]))p->ram[i]=RAM(s_addr[i]);
}
static void project(const Player *p) {
    for (int i=0;i<s_count;i++) if(personal_field(s_addr[i]))POKE(s_addr[i],p->ram[i]);
}
int mm2_coop_busy(void) {return s_on && C.ai_active;}
void mm2_coop_enemy_begin(int slot) {
    if(!s_on || cyc_mod_isolated() || slot<1 || slot>=32)return;
    CycModRegs regs;cyc_mod_regs(&regs);
    if(C.ai_active){if(C.ai_depth<32)C.ai_stack[++C.ai_depth]=regs.s;return;}
    if(!C.initialized || C.wiping)return;
    capture(&C.players[C.anchor]);
    int tx=(RAM((uint16_t)(A_obj_screen+slot))<<8)|RAM((uint16_t)(A_obj_x+slot));
    int ty=RAM((uint16_t)(A_obj_y+slot)),chosen=-1,best=0x7FFFFFFF;
    unsigned targets=mm2_coop_spawn_targets(slot);
    for(int seat=0;seat<seats();seat++) {
        Player *p=&C.players[seat];if(!(targets&(1u<<seat)) || p->dead || (C.transport&(1u<<seat)))continue;
        int x=(personal(p,A_obj_screen)<<8)|personal(p,A_obj_x),y=personal(p,A_obj_y);
        int score=abs(tx-x)+abs(ty-y);
        if(score<best){best=score;chosen=seat;}
    }
    int stopper=mm2_coop_stop_owner();
    if(slot==1 && (RAM(Z_time_stopper)&1) && stopper>=0 && !C.players[stopper].dead)chosen=stopper;
    if(chosen<0)return;
    C.ai_active=1;C.ai_seat=C.current=(uint8_t)chosen;C.ai_z2d=RAM(0x2D);
    C.ai_stack[0]=regs.s;
    project(&C.players[chosen]);mm2_slide_select_context();
    int cam=(RAM(Z_screen_id)<<8)|RAM(Z_scroll_x);
    POKE(0x2D,(uint8_t)(((RAM(A_obj_screen)<<8)|RAM(A_obj_x))-cam));
}
void mm2_coop_enemy_end(void) {
    if(!s_on || !C.ai_active || cyc_mod_isolated())return;
    CycModRegs regs;cyc_mod_regs(&regs);
    /* Empty enemy slots also pass the common next-slot hook. Only the
     * matching native call depth may close a projected AI invocation. */
    if(regs.s!=C.ai_stack[C.ai_depth])return;
    if(C.ai_depth){C.ai_depth--;return;}
    capture(&C.players[C.current]);POKE(0x2D,C.ai_z2d);
    C.ai_active=0;C.current=C.anchor;project(&C.players[C.anchor]);mm2_slide_select_context();
}
static void reaction_owner(int seat) {
    if(!C.ai_active || C.current==seat)return;
    C.current=C.ai_seat=(uint8_t)seat;project(&C.players[seat]);mm2_slide_select_context();
}
static void limit_shared_player(int seat) {
    if(!s_on || s_independent || learner_seat(seat) || !C.initialized || C.wiping || (C.transport&(1u<<seat)) ||
       C.players[seat].dead || RAM(Z_scroll_dir))return;
    int width=mm2_coop_simulation_width(),span=width-48;if(span<96)span=96;
    /* Keep this body within one span of every present partner: the
     * intersection of their windows. Partners in transport do not count. */
    int lo=-0x7FFFFFFF,hi=0x7FFFFFFF,peers=0;
    for(int other=0;other<seats();other++) {
        Player *peer=&C.players[other];
        if(other==seat || learner_seat(other) || peer->dead || ((C.transport|C.withdrawn)&(1u<<other)))continue;
        int px=(personal(peer,A_obj_screen)<<8)|personal(peer,A_obj_x);
        if(px-span>lo)lo=px-span;if(px+span<hi)hi=px+span;peers++;
    }
    if(!peers)return;
    if(lo>hi)lo=hi=(lo+hi)/2;
    int before=(RAM(A_obj_screen)<<8)|RAM(A_obj_x),x=before;
    if(x<lo)x=lo;if(x>hi)x=hi;
    if(x!=before){POKE(A_obj_screen,(uint8_t)(x>>8));POKE(A_obj_x,(uint8_t)x);POKE(A_obj_xfrac,0);}
    int y=RAM(A_obj_y)+(int8_t)RAM(Z_out_of_screen)*256,visible=y;
    if(visible<16)visible=16;if(visible>224)visible=224;
    if(visible!=y) {
        POKE(A_obj_y,(uint8_t)visible);POKE(A_obj_yfrac,0);POKE(Z_out_of_screen,0);
        POKE(A_yspd,0);POKE(A_yspd_frac,0);
    }
}
void mm2_coop_after_run(void) {
    if(!s_on || !C.initialized || C.wiping || C.ai_active || s_inside || cyc_mod_isolated() || C.players[C.anchor].dead)return;
    mm2_coop_stop_observe(0);mm2_coop_stop_restore();
    /* A private controller already resolved this exit. Do not admit it a
     * second time when the native frame reaches its after-run hook. */
    if(C.exit_ready)C.exit_ready=0;
    else if(mm2_coop_wait_both() && section_exit(RAM(Z_scroll_dir),RAM(A_obj_screen))) {
        int seat=C.anchor,direction=RAM(Z_scroll_dir),winner=seat;
        if(wait_for_partner(seat,direction,&winner))POKE(Z_scroll_dir,0);
        else {
            finish_wait(seat);
            if(winner!=seat) {
                change_anchor(winner);scene_camera(RAM(A_obj_screen)*256);
                POKE(Z_scroll_dir,C.exit_direction[winner]);
            }
        }
    }
    if(C.waiting&(1u<<C.anchor)){capture(&C.players[C.anchor]);return;}
    limit_shared_player(C.anchor);capture(&C.players[C.anchor]);
}
static void capture_chr(Player *p) {
    for(int i=0;i<256;i++)p->chr[i]=mm2_tp_native_byte((uint16_t)(0x900+i));
}
static void clear_combat(int seat) {
    mm2_coop_stop_cancel(seat);
    mm2_slide_reset_seat(seat);mm2_charge_reset_seat(seat);
    mm2_weapons_clear_pending(seat);
    for(int slot=2;slot<16;slot++)POKE((uint16_t)(A_obj_flag+slot),0);
    for(int a=0x5A0;a<0x5A6;a++)POKE((uint16_t)a,0);
    POKE(Z_hit_type,0);POKE(Z_timer,0);POKE(0xAB,0);POKE(0xAC,0);
}
static void reset_select(void) {
    memset(C.select_hold,0,sizeof C.select_hold);memset(C.select_armed,0,sizeof C.select_armed);
}
static int team_unavailable(void) {
    /* Learners never keep the team alive: with player one as the only
     * leader, player one's death restarts the team. */
    for(int seat=0;seat<seats();seat++) {
        Player *p=&C.players[seat];
        if(!learner_seat(seat) && !p->dead && (!(C.withdrawn&(1u<<seat)) || p->teleport==TELE_IN || p->teleport==TELE_OPEN))return 0;
    }
    return 1;
}
static void begin_wipe(void) {
    if(C.wiping)return;
    mm2_coop_overflow_abort();
    mm2_game_actor_abort();
    /* Death replaces the enemy's caller and eventually resets the CPU stack.
     * Its AI projection must not later restore a pre-death player/timer. */
    C.anchor=C.current;C.ai_active=C.ai_depth=0;
    C.wiping=1;C.revive_pending=C.transport=C.arrive_pending=C.follow=C.waiting=C.exit_ready=0;C.wipes++;
    for(int seat=0;seat<MM2_COOP_SEATS;seat++)C.players[seat].blast=0;
}
static int enter_native_death(CycModRegs *r) {
    /* Function-hook handling performs an RTS. Replace its continuation with
     * the native nonreturning death entry; set_regs deliberately cannot set PC.
     * The native script owns its timed animation, life decrement and stack reset. */
    unsigned next=NATIVE_DEATH-1;
    POKE((uint16_t)(0x100|(uint8_t)(r->s+1)),(uint8_t)next);
    POKE((uint16_t)(0x100|(uint8_t)(r->s+2)),(uint8_t)(next>>8));
    cyc_mod_set_regs(r);return 1;
}
static int death_hook(uint16_t addr) {
    (void)addr;
    if(!s_on || !C.initialized || C.restarting || (cyc_mod_isolated()&&!s_player_call))return 0;
    if(C.wiping && !cyc_mod_isolated())return 0;
    Player *p=&C.players[C.current];
    if(learner_seat(C.current)) {
        /* Fatal terrain/death is a live rescue, never a shared death script.
         * The existing safe-position search will retry while the anchor moves. */
        int seat=C.current;
        clear_combat(seat);
        C.learner_rescue|=(uint8_t)(1u<<seat);C.learner_away[seat]=0;
        p->dead=p->blast=p->ticks=0;p->teleport=TELE_HIDDEN;
        C.transport|=(uint8_t)(1u<<seat);C.arrive_pending&=(uint8_t)~(1u<<seat);
        POKE(A_obj_hp,28);POKE(Z_status,3);POKE(A_obj_flag,0);
        POKE(Z_invincible,255);POKE(Z_scroll_dir,0);
        capture(p);return 1;
    }
    int fresh=!p->dead;
    if(fresh) {
        p->teleport=TELE_NONE;C.transport&=(uint8_t)~(1u<<C.current);
        p->cause=RAM(Z_status);p->dead=1;p->blast=p->cause==0;p->ticks=0;
        C.deaths[C.current]++;
        clear_combat(C.current);
        mm2_audio_reset(); /* The death cue takes priority on the common APU. */
    }
    POKE(A_obj_hp,0);
    if(team_unavailable() && !cyc_mod_isolated()) {
        begin_wipe();capture(p);
        return 0; /* Only a team wipe enters the native blocking restart. */
    }
    if(fresh && !team_unavailable()) {
        int q=RAM(0x66);
        if(q<16) {POKE((uint16_t)(0x580+q),cyc_mod_peek(NATIVE_DEATH+1));POKE(0x66,(uint8_t)(q+1));}
    }
    POKE(Z_status,0);POKE(A_obj_flag,0);POKE(Z_invincible,255);POKE(Z_scroll_dir,0);
    capture(p);
    return 1; /* Return to the native caller; the common world keeps running. */
}
static int restart_hook(uint16_t addr) {
    (void)addr;
    if(!s_on || cyc_mod_isolated())return 0;
    C.restarting=(uint8_t)(C.initialized && C.wiping);
    /* Native stage entry owns the body. Select seat one before its beam,
     * even when seat two led the previous scene; retain the private inventory
     * snapshots until normal controls initialize the new stage. */
    C.initialized=0;C.anchor=C.current=0;
    C.ai_active=C.ai_depth=C.scene_active=0;
    mm2_slide_select_context();mm2_coop_view_reset();
    return 0;
}
/* The native Game Over branch clears stock at this fixed-bank instruction.
 * Do the same for both private inventories, then let native execution continue.
 * A later new game/password seeds the next team's stock from its native value. */
static int tank_reset(uint16_t addr) {
    (void)addr;
    if(s_on && !cyc_mod_isolated()) {
        for(int seat=0;seat<MM2_COOP_SEATS;seat++)personal_set(&C.players[seat],0xA7,0);
        C.tanks_initialized=0;
    }
    return 0;
}
static int checkpoint_at(int world) {
    int result=0,screen=world>>8,bank=RAM(Z_stage)&7;
    for(int i=1;i<6;i++) {
        int threshold=mm2_world_prg_byte(bank,(uint16_t)(CHECKPOINT_MAPSETS+i));
        if(screen<threshold)break;
        result=i;
    }
    return result;
}
static int clear_tile(int c) {return c==0 || c==2 || c==4;}
static int floor_tile(int c) {return c==1 || (c>=5&&c<=7);}
/* Seat two prefers the anchor's right, seat three its left. */
static const int SAFE_RIGHT[]={24,-24,0,8,-8,16,-16,32,-32};
static const int SAFE_LEFT[]={-24,48,0,-8,8,-16,16,-32,32,24};
static int safe_position_from(const int *offset,int count,int *x,int *y) {
    int status=RAM(Z_status),base=(RAM(A_obj_screen)<<8)|RAM(A_obj_x),yy=RAM(A_obj_y);
    if(status<3 || status>8 || status==6 || yy<16 || yy>222 || RAM(Z_scroll_dir) || RAM(Z_out_of_screen))return 0;
    if(!cyc_mod_isolate_begin())return 0;
    int found=0;
    for(int i=0;i<count;i++) {
        int xx=base+offset[i];
        if(xx<RAM(0x14)*256+8 || xx>(RAM(0x15)+1)*256-9)continue;
        if(clear_tile(mm2_bp_probe_class(xx-8,yy-12)) && clear_tile(mm2_bp_probe_class(xx+8,yy-12)) &&
           clear_tile(mm2_bp_probe_class(xx,yy)) && floor_tile(mm2_bp_probe_class(xx-6,yy+12)) &&
           floor_tile(mm2_bp_probe_class(xx+6,yy+12))) {*x=xx;*y=yy;found=1;break;}
    }
    cyc_mod_isolate_end();return found;
}
static int safe_position(int *x,int *y) {return safe_position_from(SAFE_RIGHT,sizeof SAFE_RIGHT/sizeof *SAFE_RIGHT,x,y);}
static int safe_position_left(int *x,int *y) {return safe_position_from(SAFE_LEFT,sizeof SAFE_LEFT/sizeof *SAFE_LEFT,x,y);}
static void initialize_players(void) {
    Player old[MM2_COOP_SEATS],base={0};memcpy(old,C.players,sizeof old);
    int stage=RAM(Z_stage),same_restart=C.restarting && C.stage==stage;
    /* Native Wily 2-6 entry deliberately skips the normal weapon refill. */
    int carry=C.stage>=8 && stage>=9 && stage!=C.stage;
    int retain=same_restart || carry,x=0,y=0;
    capture(&base);capture_chr(&base);C.anchor=C.current=0;
    int safe=safe_position(&x,&y),x3=0,y3=0,safe3=seats()>2 && safe_position_left(&x3,&y3);
    for(int seat=0;seat<seats();seat++) {
        C.current=(uint8_t)seat;project(&base);
        clear_combat(seat);
        if(seat==1 && safe) {POKE(A_obj_screen,(uint8_t)(x>>8));POKE(A_obj_x,(uint8_t)x);POKE(A_obj_y,(uint8_t)y);}
        if(seat==2 && safe3) {POKE(A_obj_screen,(uint8_t)(x3>>8));POKE(A_obj_x,(uint8_t)x3);POKE(A_obj_y,(uint8_t)y3);}
        if(retain) {
            if(same_restart)POKE(Z_weapon,0);
            for(int a=0x9C;a<=0xA6;a++)POKE((uint16_t)a,(uint8_t)personal(&old[seat],a));
        }
        if(s_separate_etanks && C.tanks_initialized)POKE(0xA7,(uint8_t)personal(&old[seat],0xA7));
        POKE(A_obj_hp,28);POKE(Z_invincible,0);
        mm2_weapons_refresh_graphics();
        Player *p=&C.players[seat];p->dead=p->blast=p->ticks=p->cause=p->teleport=p->arrival_heal=0;
        p->beam_y=p->beam_floor=0;p->arrival_status=p->arrival_ladder=p->arrival_pointer=0;
        p->held=old[seat].held;p->previous=p->held;
        capture(p);if(!seat)capture_chr(p);
    }
    C.current=0;project(&C.players[0]);mm2_slide_select_context();
    C.initialized=1;C.tanks_initialized=1;C.stage=RAM(Z_stage);C.checkpoint=RAM(0xB0);
    C.wiping=C.restarting=C.revive_pending=C.transport=C.arrive_pending=C.scene_active=0;mm2_coop_view_reset();
    C.learner_rescue=0;memset(C.learner_away,0,sizeof C.learner_away);
    C.withdrawn=C.follow=C.waiting=C.exit_ready=0;reset_select();memset(C.select_previous,0,sizeof C.select_previous);
    C.ai_active=C.ai_depth=0;C.ai_seat=0;
}
static uint8_t reverse(uint8_t x) {
    x=(uint8_t)((x>>4)|(x<<4));x=(uint8_t)(((x&0xCC)>>2)|((x&0x33)<<2));
    return (uint8_t)(((x&0xAA)>>1)|((x&0x55)<<1));
}
static void controls(Player *p) {
    uint8_t held=p->held;
    POKE(Z_joy_held,held);POKE(Z_joy_edge,p->previous);
    POKE(Z_joy_new,(uint8_t)(held&~p->previous));
    p->previous=held;
}
static void restore_ram(const uint8_t saved[2048],int sounds) {
    uint8_t tracks[16];int begin=saved[0x66],end=RAM(0x66);
    if (sounds && begin<=end && end<=16) memcpy(tracks,mm2_bp_ram+0x580,16);
    else end=begin;
    for(int i=0;i<2048;i++) if(RAM((uint16_t)i)!=saved[i]) POKE((uint16_t)i,saved[i]);
    if(end>begin) {
        for(int i=begin;i<end;i++)POKE((uint16_t)(0x580+i),tracks[i]);
        POKE(0x66,(uint8_t)end);
    }
    mm2_coop_stop_restore();
}
static int boss_intro(void) {
    int ai=RAM(Z_boss_ai),boss=RAM(RAM_zcurrent_boss);
    /* Dragon's chase remains playable; only its bar refill pauses input.
     * Guts Tank also has a separate approach after loading its body. */
    return (ai==1 && boss!=8) || (boss==8 && ai==4) || (boss==10 && ai==2);
}
int mm2_coop_menu_ready(int seat) {
    if(!s_on || seat<0 || seat>=seats() || !C.initialized || C.wiping || C.ai_active || C.scene_active || s_inside ||
       C.players[seat].dead || (C.transport&(1u<<seat)) ||
       mm2_scene_get()!=MM2_SCENE_STAGE || RAM(Z_scroll_dir) || (RAM(Z_time_stopper)&4) ||
       boss_intro() || RAM(Z_boss_ai)==0xFF || RAM(0xBD))return 0;
    int status=personal(&C.players[seat],Z_status);
    return status>=3 && status<=10 && personal(&C.players[seat],A_obj_hp)>0;
}
int mm2_coop_menu_select(int seat,int weapon) {
    if(!mm2_coop_menu_ready(seat) || weapon<0 || weapon>11 ||
       (weapon && !(RAM(weapon<=8?0x9A:0x9B)&(1u<<(weapon<=8?weapon-1:weapon-9)))))return 0;
    if(personal(&C.players[seat],Z_weapon)==weapon)return 1;
    if(!mm2_world_ready() && !mm2_world_init())return 0;
    uint8_t saved[2048];memcpy(saved,mm2_bp_ram,sizeof saved);int previous=C.current;
    /* Preserve the last world picture before a weapon upload reuses CHR RAM. */
    mm2_ws_precompose();C.current=(uint8_t)seat;project(&C.players[seat]);
    clear_combat(seat);POKE(Z_weapon,(uint8_t)weapon);
    int ok=mm2_weapons_refresh_graphics();capture(&C.players[seat]);
    restore_ram(saved,0);C.current=(uint8_t)previous;
    if(previous==seat)project(&C.players[seat]);
    mm2_slide_select_context();return ok;
}
int mm2_coop_menu_tank(int seat) {
    if(!mm2_coop_menu_ready(seat) || !mm2_coop_read(seat,0xA7) || personal(&C.players[seat],A_obj_hp)>=28)return 0;
    int stock=mm2_coop_read(seat,0xA7)-1;
    if(s_separate_etanks) {
        personal_set(&C.players[seat],0xA7,stock);
        if(C.current==seat)POKE(0xA7,(uint8_t)stock);
    } else POKE(0xA7,(uint8_t)stock); /* Shared requests retain stable seat order. */
    personal_set(&C.players[seat],A_obj_hp,28);
    if(C.current==seat)POKE(A_obj_hp,28);
    return 1;
}
void mm2_coop_menu_resume(void) {
    for(int seat=0;seat<seats();seat++) {
        C.players[seat].previous=C.players[seat].held;
        personal_set(&C.players[seat],Z_joy_new,0);
        personal_set(&C.players[seat],Z_joy_edge,C.players[seat].held);
        mm2_weapons_clear_pending(seat);
    }
    POKE(Z_joy_held,0);POKE(Z_joy_edge,0);POKE(Z_joy_new,0);
}
/* _check_scroll's table tests, using the initiating body instead of the
 * native camera. Independent players can reach either end of the same run. */
static int section_exit(int direction,int screen) {
    static const uint8_t start_flags[]={0,0x40,0,0x80,0x20};
    static const uint8_t end_flags[]={0,0x80,0x20,0x40,0};
    if(direction<1 || direction>4)return 0;
    int index=RAM(0x38),bank=RAM(Z_stage)&7;
    if(screen && screen==RAM(0x14) && index &&
       (mm2_world_prg_byte(bank,(uint16_t)(0xB400+index-1))&start_flags[direction]))return 1;
    return screen==RAM(0x15) &&
        (mm2_world_prg_byte(bank,(uint16_t)(0xB400+index))&end_flags[direction]);
}
static int private_pit(void) {
    return RAM(Z_scroll_dir)==3 && !section_exit(3,RAM(A_obj_screen));
}
static int collision_hook_allowed(const char *id,int mode) {
    if(!strcmp(id,"mm2.coop.death"))return 1;
    if(!strcmp(id,"mm2.coop.item-ride"))return mode==1;
    if(!strcmp(id,"mm2.proto.muzzle"))return mode==1;
    if(!strcmp(id,"mm2.coop.block-screen"))return mode==1;
    if(mode==1 && !strncmp(id,"mm2.widescreen.stand-",21))return 1;
    return mode==2 && (!strncmp(id,"mm2.proto.damage-",17) || !strncmp(id,"mm2.proto.reflect-",18) || !strcmp(id,"mm2.proto.recoil") ||
        !strcmp(id,"mm2.proto.shield") || !strcmp(id,"mm2.bp.contact") || !strncmp(id,"mm2.bp.hit-",11));
}
static int controller_hooks(int enable) {
    int count=nes_mod_function_hook_count();
    if(enable) {
        if(count>s_hook_capacity) {
            HookSetting *next=(HookSetting *)realloc(s_hook_settings,(size_t)count*sizeof *next);
            if(!next)return 0;
            s_hook_settings=next;s_hook_capacity=count;
        }
        /* Controller calls permit the death boundary. Collision calls also
         * retain the selected character's shield, recoil and shot damage.
         * Shared world/graphics observers must never run speculatively. */
        for(int i=0;i<count;i++) {
            HookSetting *s=&s_hook_settings[i];
            nes_mod_function_hook_at(i,&s->id,NULL,&s->enabled,NULL);
            if(s->enabled && !collision_hook_allowed(s->id,enable))nes_mod_set_function_hook_enabled(s->id,0);
        }
        cyc_mod_allow_isolated_hooks(true);
    } else {
        cyc_mod_allow_isolated_hooks(false);
        for(int i=0;i<count;i++) {
            HookSetting *s=&s_hook_settings[i];
            nes_mod_set_function_hook_enabled(s->id,s->enabled);
        }
    }
    return 1;
}
static int block_screen(uint16_t addr) {
    (void)addr;
    if(!s_on || !C.initialized)return 0;
    CycModRegs r;cyc_mod_regs(&r);
    if(r.x>=16 || RAM((uint16_t)(A_obj_screen+16+r.x))==RAM(0x09))return 0;
    if(r.s<2){C.failures++;return 0;}
    /* Continue the native candidate loop when this block belongs to another
     * world page. Its original local X/Y test cannot distinguish the pages. */
    unsigned next=0xCBA4-1;r.s=(uint8_t)(r.s-2);
    POKE((uint16_t)(0x100|(uint8_t)(r.s+1)),(uint8_t)next);
    POKE((uint16_t)(0x100|(uint8_t)(r.s+2)),(uint8_t)(next>>8));
    cyc_mod_set_regs(&r);return 1;
}
static void commit_bubble(int k,const uint8_t *ram) {
    int slot=16+k;
    for(int base=0x100;base<=0x130;base+=0x10)POKE((uint16_t)(base+k),ram[base+k]);
    POKE((uint16_t)(0x160+k),ram[0x160+k]);POKE((uint16_t)(0x170+k),ram[0x170+k]);
    for(int base=0x400;base<=0x6E0;base+=0x20) {
        if(base>=0x500 && base<0x600)continue;
        POKE((uint16_t)(base+slot),ram[base+slot]);
    }
}
static int player_call(uint16_t routine,CycModRegs *regs,int projectile_view,uint8_t *scroll) {
    if(scroll)*scroll=0;
    uint8_t stand_before[16];
    uint8_t actor_before[16],bubbles[2048];unsigned bubble_mask=0;
    for(int k=0;k<16;k++)stand_before[k]=RAM((uint16_t)(A_obj_temp+16+k));
    for(int k=0;k<16;k++)actor_before[k]=RAM((uint16_t)(A_obj_flag+16+k));
    if(!cyc_mod_isolate_begin())return 0;
    if(projectile_view) {
        int x=(RAM(A_obj_screen)<<8)|RAM(A_obj_x),cam=x-128;
        int left=RAM(0x14)*256,right=(RAM(0x15)+1)*256-256;
        if(cam<left)cam=left;if(cam>right)cam=right;
        POKE(Z_screen_id,(uint8_t)(cam>>8));POKE(Z_scroll_x,(uint8_t)cam);
    }
    int hooked=routine==0x84F9;
    if(hooked && !controller_hooks(1)) {cyc_mod_isolate_end();return 0;}
    int previous_call=s_player_call;s_player_call=1;
    int ok=1;
    if(routine==0x84F9) {
        /* Arrival advances from the sprite pass, where bank $0A is mapped.
         * The controller lives in $0E; keep this switch inside the isolate. */
        CycModRegs bank=*regs;bank.a=14;ok=cyc_mod_call(0xC000,&bank);
    }
    if(ok)ok=cyc_mod_call(routine,regs);
    if(ok)mm2_coop_stop_observe(projectile_view);
    if(ok && routine==0x84F9 && C.players[C.current].dead) {
        POKE(Z_status,0);POKE(A_obj_hp,0);POKE(A_obj_flag,0);POKE(Z_invincible,255);
    }
    if(ok && routine==0x84F9 && private_pit()) {
        POKE(Z_status,1);death_hook(NATIVE_DEATH);
    }
    if(ok && scroll)*scroll=RAM(Z_scroll_dir);
    s_player_call=previous_call;
    if(hooked)controller_hooks(0);
    uint8_t result[MAX_PERSONAL],sound[16];int count=0;
    if(ok) {
        for(int i=0;i<s_count;i++)result[i]=RAM(s_addr[i]);
        count=RAM(0x66);memcpy(sound,mm2_bp_ram+0x580,16);
        if(routine==0x84F9)for(int k=0;k<16;k++) {
            int slot=16+k;
            /* The native terrain handler emits a harmless water bubble into
             * the shared actor pool. Commit that new actor, without leaking
             * the controller's speculative terrain, camera or device state. */
            if(!(actor_before[k]&OBJ_EXISTS) && (RAM((uint16_t)(A_obj_flag+slot))&OBJ_EXISTS) &&
               RAM((uint16_t)(A_obj_ptr+slot))==0x0E)bubble_mask|=1u<<k;
            if((RAM((uint16_t)(A_obj_flag+slot))&OBJ_EXISTS) && RAM((uint16_t)(A_obj_ptr+slot))==0x13 &&
                RAM((uint16_t)(A_obj_temp+slot))==(uint8_t)(stand_before[k]+1))s_stand_triggers|=(uint16_t)(1u<<k);
        }
        if(bubble_mask)memcpy(bubbles,mm2_bp_ram,sizeof bubbles);
    }
    cyc_mod_isolate_end();
    /* Native terrain queries switch MMC1 banks. Their device effects remain
     * in the scratch machine; only the personal result and sound requests
     * cross this boundary. Never commit the native caller's stack or world. */
    if(ok) {
        for(int k=0;k<16;k++)if(bubble_mask&(1u<<k)) {
            mm2_proto_forget_drop(16+k);commit_bubble(k,bubbles);
        }
        for(int i=0;i<s_count;i++)if(personal_field(s_addr[i]))POKE(s_addr[i],result[i]);
        if(count>=RAM(0x66) && count<=16) {
            for(int i=RAM(0x66);i<count;i++)POKE((uint16_t)(0x580+i),sound[i]);
            POKE(0x66,(uint8_t)count);
        }
    }
    return ok;
}
static void queue_sound(int sound) {
    int n=RAM(0x66);if(n<16){POKE((uint16_t)(0x580+n),(uint8_t)sound);POKE(0x66,(uint8_t)(n+1));}
}
static int collect_pickup(void) {
    int type=RAM(0xAD),seat=C.current;
    if(type<0x76 || type>0x7B)return 0;
    POKE(0xAD,0);C.pickups[seat]++;
    if(type<=0x79) {
        int addr=A_obj_hp,amount=(type&1)?2:10;
        if(type>=0x78) {
            int weapon=RAM(Z_weapon);if(!weapon || weapon>11)return 1;
            addr=0x9B+weapon;
        }
        int before=RAM((uint16_t)addr),after=before+amount;if(after>28)after=28;
        if(after>before){POKE((uint16_t)addr,(uint8_t)after);queue_sound(0x28);}
    } else if(type==0x7A) {
        if(RAM(0xA7)<4)POKE(0xA7,(uint8_t)(RAM(0xA7)+1));queue_sound(0x42);
    } else if(RAM(0xA8)<99) {
        POKE(0xA8,(uint8_t)(RAM(0xA8)+1));queue_sound(0x42);
    }
    return 1;
}
static int combat_world_field(int a) {
    if((a>=0x100 && a<0x160) || a==0x66 || (a>=0x580 && a<0x590) ||
       (a==0xA7 && !s_separate_etanks) || a==0xA8 || a==0xB4)return 1;
    if(a>=0x400 && a<0x700 && !(a>=0x500 && a<0x600)) {
        int slot=a&31;return slot==1 || slot>=16;
    }
    return 0;
}
static int world_x(int slot) {return (RAM((uint16_t)(A_obj_screen+slot))<<8)|RAM((uint16_t)(A_obj_x+slot));}
enum { CAPSULE_REACH=12 };
static int capsule_kind(int slot) {
    int type=RAM((uint16_t)(A_obj_ptr+slot));return type>=0x7C && type<=0x7E;
}
static int capsule_near(int seat,int target) {
    const Player *p=&C.players[seat];
    if(p->dead || ((C.withdrawn|C.transport)&(1u<<seat)))return 0;
    int dx=((personal(p,A_obj_screen)<<8)|personal(p,A_obj_x))-world_x(target);
    int dy=personal(p,A_obj_y)-RAM((uint16_t)(A_obj_y+target));
    return abs(dx)<=CAPSULE_REACH && abs(dy)<24 && personal(p,Z_status)!=0 &&
        !personal(p,Z_out_of_screen) && personal(p,A_obj_hp)>0;
}
/* A participant: alive and not withdrawn. Every participant must enter a
 * Wily teleporter pod together. */
static int participant(int seat) {return !learner_seat(seat) && !C.players[seat].dead && !(C.withdrawn&(1u<<seat));}
static int capsule_missing_for(int slot) {
    for(int seat=0;seat<seats();seat++)if(participant(seat) && !capsule_near(seat,slot))return seat;
    return -1;
}
int mm2_coop_capsule_waiter(void) {
    if(!s_on || leaders()<2 || !C.initialized || C.wiping || C.scene_active || C.stage!=12 ||
       C.transport)return -1;
    for(int seat=0;seat<seats();seat++)if(participant(seat))for(int slot=16;slot<32;slot++)
        if((RAM((uint16_t)(A_obj_flag+slot))&OBJ_EXISTS) && capsule_kind(slot) &&
           capsule_near(seat,slot) && capsule_missing_for(slot)>=0)return seat;
    return -1;
}
/* The first participant a waiting pod still needs; -1 when none. */
int mm2_coop_capsule_missing(void) {
    int waiter=mm2_coop_capsule_waiter();if(waiter<0)return -1;
    for(int slot=16;slot<32;slot++)
        if((RAM((uint16_t)(A_obj_flag+slot))&OBJ_EXISTS) && capsule_kind(slot) && capsule_near(waiter,slot))
            return capsule_missing_for(slot);
    return -1;
}
static int item_ride(uint16_t addr) {
    (void)addr;
    if(!s_on || !C.initialized || C.wiping || C.ai_active || mm2_coop_menu_active() ||
       (cyc_mod_isolated() && !s_player_call) || RAM(Z_out_of_screen))return 0;
    int x=world_x(0),before=RAM(0x2E)+12,after=RAM(0x0A);
    if(before>255)return 0;
    /* Apply the native landing test to both Item pools, regardless of the
     * rider's selected weapon. Native world platforms keep their own path. */
    for(int pass=0;pass<seats();pass++) {
        int owner=(C.current+pass)%seats();
        if(C.players[owner].dead || ((C.transport|C.withdrawn)&(1u<<owner)))continue;
        for(int slot=4;slot>=2;slot--) {
            int own=owner==C.current;
#define ITEM(a) (own?RAM((uint16_t)(a)):personal(&C.players[owner],(a)))
            int ptr=ITEM(A_obj_ptr+slot),width=ITEM(0x59E + slot),surface=ITEM(0x5A1+slot);
            if(ptr<0x38 || ptr>0x3A || !(ITEM(A_obj_flag+slot)&OBJ_EXISTS) || !width)continue;
            int px=(ITEM(A_obj_screen+slot)<<8)|ITEM(A_obj_x+slot);
            if(abs(px-x)>=width || ITEM(A_obj_y+slot)<before || surface>after)continue;
            if(ptr==0x3A) {
                int value=ITEM(A_obj_temp+slot)|0x80;
                personal_set(&C.players[owner],A_obj_temp+slot,value);
                if(own)POKE((uint16_t)(A_obj_temp+slot),(uint8_t)value);
                else if(owner==C.anchor)s_item_contacts|=1u<<slot;
            }
            POKE(A_obj_y,(uint8_t)(surface-12));POKE(A_obj_yfrac,0);POKE(Z_out_of_screen,0);
            POKE(A_yspd_frac,0);POKE(A_yspd,0xFF);POKE(Z_slip_wind,1);
            POKE(Z_wind_toward,(uint8_t)(ITEM(A_obj_flag+slot)&OBJ_FACING_RIGHT));
            POKE(0x4F,(uint8_t)ITEM(A_xspd_frac+slot));POKE(0x50,(uint8_t)ITEM(A_xspd+slot));
#undef ITEM
            mm2_coop_item_stood(C.current,owner);
            CycModRegs r;cyc_mod_regs(&r);r.p|=1;cyc_mod_set_regs(&r);return 1;
        }
    }
    return 0;
}
/* The native enemy/boss AI still runs exactly once. Its collision entry
 * checks each personal context and commits only the shared actor, respawn,
 * hit-immunity and sound fields; CPU/device/RNG/stack state stays isolated. */
static int combat_call(int seat,int target,uint16_t routine,CycModRegs *r,int *contact,uint8_t scratch[16]) {
    if(!cyc_mod_isolate_begin())return 0;
    int owner=C.current,before_hp=RAM((uint16_t)(A_obj_hp+target));
    uint8_t before[MAX_PERSONAL];memcpy(before,C.players[seat].ram,sizeof before);
    int player_hp_before=personal(&C.players[seat],A_obj_hp);
    C.current=(uint8_t)seat;project(&C.players[seat]);mm2_slide_select_context();
    int weapon=routine==WEAPON_ENEMY || routine==WEAPON_BOSS,boss=target==1;
    int target_x=world_x(target),dx=world_x(0)-target_x;
    /* Both bodies may enter anywhere inside the visible pod. Keep the
     * native pose/vertical test and shared script, without requiring two
     * controllers to align on the same two-pixel collision center. */
    if(!weapon && !boss && capsule_kind(target) && abs(dx)<=CAPSULE_REACH)dx=0;
    uint8_t cx[10],flags[10],masked[10]={0};
    for(int s=2;s<10;s++) {
        cx[s]=RAM((uint16_t)(A_coll_x+s));flags[s]=RAM((uint16_t)(A_obj_flag+s));
        int d=world_x(s)-target_x;
        if(weapon && (d<=-128 || d>=128)) {masked[s]=1;POKE((uint16_t)(A_obj_flag+s),(uint8_t)(flags[s]&~1));}
        POKE((uint16_t)(A_coll_x+s),(uint8_t)((boss?RAM(A_obj_x+1):128)+d));
    }
    if(!boss){POKE(0x2D,(uint8_t)(128+dx));POKE(0x2E,128);POKE(0x2F,0);}
    POKE(Z_sprite_slot,(uint8_t)target);
    if(!weapon)POKE(1,0);if(weapon && boss)POKE(2,0);
    int ok=1,old_call=s_player_call;s_player_call=1;
    if(weapon || (dx>-128 && dx<128)) {
        ok=controller_hooks(2);
        if(ok){ok=cyc_mod_call(routine,r);controller_hooks(0);}
    }
    s_player_call=old_call;
    if(ok) {
        if(C.players[seat].dead){POKE(Z_status,0);POKE(A_obj_hp,0);POKE(A_obj_flag,0);POKE(Z_invincible,255);}
        if(!weapon)collect_pickup();
        for(int s=2;s<10;s++) {
            POKE((uint16_t)(A_coll_x+s),cx[s]);
            if(masked[s])POKE((uint16_t)(A_obj_flag+s),flags[s]);
        }
        capture(&C.players[seat]);
        if(contact)*contact=weapon?(boss?RAM(2):(before_hp!=RAM((uint16_t)(A_obj_hp+target)) || memcmp(before,C.players[seat].ram,sizeof before)!=0)):
            (RAM(1) || RAM(A_obj_hp)<player_hp_before);
        if(scratch)memcpy(scratch,mm2_bp_ram,16);
    }
    uint8_t result[2048];if(ok)memcpy(result,mm2_bp_ram,sizeof result);
    cyc_mod_isolate_end();
    if(ok) {
        for(int a=0;a<2048;a++)if(combat_world_field(a) && RAM((uint16_t)a)!=result[a])POKE((uint16_t)a,result[a]);
    } else C.failures++;
    C.current=(uint8_t)owner;project(&C.players[owner]);mm2_slide_select_context();
    return ok;
}
/* Test each participating body against this pod in a scratch machine.
 * Native pose/height rules remain; horizontal entry covers the visible pod.
 * Waiting never consumes a pod or lends it another pod's boss selector. */
static int capsule_pair_ready(int target,const CycModRegs *original) {
    int owner=C.current,ready=1;
    for(int seat=0;seat<seats();seat++) {
        if(learner_seat(seat))continue;
        Player *p=&C.players[seat];
        if(p->dead || (C.withdrawn&(1u<<seat)))continue;
        if(!capsule_near(seat,target)){ready=0;break;}
        if(!cyc_mod_isolate_begin()){C.failures++;ready=0;break;}
        C.current=(uint8_t)seat;project(p);
        POKE(0x2D,128);POKE(0x2E,128);POKE(0x2F,0);
        POKE(Z_sprite_slot,(uint8_t)target);POKE(1,0);
        CycModRegs r=*original;
        int ok=cyc_mod_call(CONTACT_ENEMY,&r);
        int hit=ok && RAM(0xAD)==RAM((uint16_t)(A_obj_ptr+target));
        if(!ok)C.failures++;
        cyc_mod_isolate_end();
        if(!hit){ready=0;break;}
    }
    C.current=(uint8_t)owner;
    return ready;
}
static int contact_pair(uint16_t routine) {
    if(!s_on || !C.initialized || C.wiping || s_inside || cyc_mod_isolated())return 0;
    CycModRegs original,r;cyc_mod_regs(&original);r=original;
    int target=routine==CONTACT_BOSS?1:original.x;
    if(target!=1 && (target<16 || target>31))return 0;
    int owner=C.current,response=owner,touched=0;
    /* First native capsule contact owns the common scene. A second player
     * touching another pod this frame must not overwrite its boss selector. */
    int scene_owned=C.scene_active;
    for(int seat=0;seat<seats();seat++)if(personal(&C.players[seat],0xAD)>=0x7C)scene_owned=1;
    if(target!=1 && RAM((uint16_t)(A_obj_ptr+target))>=0x7C && scene_owned) {
        POKE(1,0);cyc_mod_set_regs(&original);return 1;
    }
    uint8_t response_scratch[16];int have_response=0;
    CycModRegs response_regs=original;
    capture(&C.players[owner]);s_inside=1;
    int kind=RAM((uint16_t)(A_obj_ptr+target));
    if(target>=16 && kind>=0x7C && kind<=0x7E && !capsule_pair_ready(target,&original)) {
        s_inside=0;POKE(1,0);cyc_mod_set_regs(&original);return 1;
    }
    int ballistic=target>=16 && (kind==0x35 || kind==0x5A || kind==0x6E || kind==0x6F);
    for(int order=0;order<seats();order++) {
        int seat=ballistic?(owner+order)%seats():order;
        if(learner_seat(seat) && target>=16 && kind>=0x7C && kind<=0x7E)continue;
        if(C.players[seat].dead || (C.transport&(1u<<seat)) || !(RAM((uint16_t)(A_obj_flag+target))&OBJ_EXISTS))continue;
        r=original;int hit=0,hp=personal(&C.players[seat],A_obj_hp);uint8_t scratch[16];
        int flag=RAM((uint16_t)(A_obj_flag+target)),xs=RAM((uint16_t)(A_xspd+target)),ys=RAM((uint16_t)(A_yspd+target));
        if(combat_call(seat,target,routine,&r,&hit,scratch)) {
            C.contacts[seat]++;
            if(hit) {response=seat;touched|=hit;memcpy(response_scratch,scratch,16);response_regs=r;have_response=1;}
            if(personal(&C.players[seat],A_obj_hp)<hp)C.hits[seat]++;
            /* A small bullet's native handler reacts once to its first
             * body hit or shield reflection, including overlapping players. */
            if(ballistic && (hit || flag!=RAM((uint16_t)(A_obj_flag+target)) ||
                xs!=RAM((uint16_t)(A_xspd+target)) || ys!=RAM((uint16_t)(A_yspd+target))))break;
        }
    }
    s_inside=0;
    if(team_unavailable()) {
        begin_wipe();POKE(A_obj_hp,0);POKE(Z_status,C.players[C.anchor].cause);
        return enter_native_death(&original);
    }
    if(have_response) {
        if(C.ai_active)reaction_owner(response);
        else if(response!=owner)touched=0;
        for(int i=0;i<16;i++)POKE((uint16_t)i,response_scratch[i]);r=response_regs;
    }
    int stopper=mm2_coop_stop_owner();
    if(routine==CONTACT_BOSS && C.ai_active && (RAM(Z_time_stopper)&1) && stopper>=0)
        reaction_owner(stopper);
    r.pc=original.pc;r.s=original.s;r.x=(uint8_t)target;
    POKE(1,(uint8_t)touched);cyc_mod_set_regs(&r);return 1;
}
int mm2_coop_contact(void) {return contact_pair(CONTACT_ENEMY);}
static int boss_contact(uint16_t addr) {return contact_pair(addr);}
static int boss_ai_begin(uint16_t addr) {
    (void)addr;if(RAM(Z_boss_ai))mm2_coop_enemy_begin(1);return 0;
}
static int boss_ai_end(uint16_t addr) {(void)addr;mm2_coop_enemy_end();return 0;}
static int metal_shot_input(uint16_t addr) {
    (void)addr;
    if(!s_on || !C.ai_active || cyc_mod_isolated())return 0;
    int pressed=0;
    for(int other=0;other<seats();other++)
        if(other!=C.current && !C.players[other].dead && !((C.transport|C.withdrawn)&(1u<<other)) &&
           (personal(&C.players[other],Z_joy_new)&BTN_B))pressed=1;
    if(!pressed)return 0;
    /* Metal Man's grounded AI reads a fresh B press before its native
     * timer and distance tests. Keep its target and CPU branch intact. */
    CycModRegs r;cyc_mod_regs(&r);r.a|=BTN_B;cyc_mod_set_regs(&r);
    return 0;
}
static int weapon_collision(uint16_t addr) {
    if(!s_on || !C.initialized || C.wiping || s_inside || cyc_mod_isolated())return 0;
    CycModRegs original,r;cyc_mod_regs(&original);r=original;
    int boss=addr==WEAPON_BOSS,target=boss?1:original.x;
    if(target!=1 && (target<16 || target>31))return 0;
    capture(&C.players[C.current]);s_inside=1;
    uint8_t result[16]={0};int handled=0,shooter=-1;
    for(int seat=0;seat<seats();seat++) {
        if(C.players[seat].dead || (C.transport&(1u<<seat)))continue;
        int hp=RAM((uint16_t)(A_obj_hp+target)),hit=0;r=original;
        if(combat_call(seat,target,addr,&r,&hit,result)) {
            handled=1;
            if(RAM((uint16_t)(A_obj_hp+target))<hp && !RAM((uint16_t)(A_obj_hp+target)))C.kills[seat]++;
            if((r.p&1) || hit){shooter=seat;break;}
        }
    }
    s_inside=0;if(!handled){cyc_mod_set_regs(&original);return 0;}
    if(shooter>=0)reaction_owner(shooter);
    for(int i=0;i<16;i++)POKE((uint16_t)i,result[i]);
    r.pc=original.pc;r.s=original.s;if(!boss)r.x=(uint8_t)target;
    cyc_mod_set_regs(&r);return 1;
}
static void start_departure(int seat) {
    Player *p=&C.players[seat];int owner=C.current;
    uint8_t saved[2048];memcpy(saved,mm2_bp_ram,sizeof saved);
    C.current=(uint8_t)seat;project(p);clear_combat(seat);
    int y=RAM(A_obj_y)+(int8_t)RAM(Z_out_of_screen)*256;
    if(y<0 || y>239) {
        p->teleport=TELE_HIDDEN;p->beam_y=-8;p->beam_floor=0;POKE(A_obj_flag,0);
    } else {
        p->teleport=TELE_OUT;p->beam_y=p->beam_floor=(int16_t)y;
        POKE(A_obj_ptr,0x26);POKE(A_anim_lo,0);POKE(A_anim_hi,0);
    }
    POKE(Z_status,11);POKE(Z_invincible,0);capture(p);
    restore_ram(saved,0);C.current=(uint8_t)owner;mm2_slide_select_context();
    C.transport|=(uint8_t)(1u<<seat);reset_select();queue_sound(0x3A);
}
/* Wait at a real section boundary. Ladder users can retreat from the edge;
 * a body falling through a downward exit waits quietly outside the room.
 * The native script owns the transition and progression flags. */
static int wait_for_partner(int seat,int direction,int *winner) {
    Player *p=&C.players[seat];
    *winner=seat;
    unsigned peers=0;
    for(int other=0;other<seats();other++)if(other!=seat && participant(other))peers|=1u<<other;
    if(!peers)return 0;
    if(direction==2 || direction==4) {
        /* Horizontal section links are native shutters. Keep the first
         * players at the contact column until every partner reaches it. */
        int edge=direction==2?0xE8:0x18,all=1;
        for(int other=0;other<seats();other++)if(peers&(1u<<other)) {
            Player *peer=&C.players[other];
            int peer_x=personal(peer,A_obj_x);
            if(!(!(C.transport&(1u<<other)) && !personal(peer,Z_out_of_screen) &&
               (personal(peer,A_obj_flag)&OBJ_EXISTS) &&
               personal(peer,A_obj_screen)==RAM(A_obj_screen) &&
               (direction==2?peer_x>=edge:peer_x<=edge)))all=0;
        }
        if(all)return 0;
        POKE(A_obj_x,(uint8_t)edge);POKE(A_obj_xfrac,0);
        return 1;
    }
    capture(p);
    C.exit_direction[seat]=(uint8_t)direction;C.exit_screen[seat]=RAM(A_obj_screen);
    C.exit_out[seat]=RAM(Z_out_of_screen);C.exit_y[seat]=RAM(A_obj_y);
    if((C.waiting&peers)==peers) {
        int same=1,first=seat;
        for(int other=0;other<seats();other++)if(peers&(1u<<other)) {
            if(C.exit_direction[other]!=direction || C.exit_screen[other]!=RAM(A_obj_screen))same=0;
            if(other<first)first=other;
        }
        if(!same) {
            /* Conflicting requests have one stable winner regardless of
             * which controller runs first or reached its edge first: the
             * lowest participating seat, from its recorded exit. */
            *winner=first;
            if(first!=seat) {
                Player *lead=&C.players[first];
                personal_set(lead,A_obj_screen,C.exit_screen[first]);
                personal_set(lead,A_obj_y,C.exit_y[first]);
                personal_set(lead,Z_out_of_screen,C.exit_out[first]);
            }
        }
        return 0;
    }
    if(direction==3 && RAM(Z_status)!=9 && RAM(Z_status)!=10) {
        /* Re-running gravity against an inward clamp makes a falling body
         * bounce forever. Suspend only this body, using the existing hidden
         * transport path, until the native room script can carry both seats. */
        p->teleport=TELE_HIDDEN;C.transport|=(uint8_t)(1u<<seat);
        POKE(A_obj_y,248);POKE(Z_out_of_screen,1);
    } else {
        POKE(A_obj_y,(uint8_t)(direction==1?16:224));POKE(Z_out_of_screen,0);
    }
    POKE(A_obj_yfrac,0);
    POKE(A_yspd,0);POKE(A_yspd_frac,0);
    C.waiting|=(uint8_t)(1u<<seat);capture(p);return 1;
}
static void finish_wait(int seat) {
    (void)seat;
    for(int i=0;i<seats();i++)if((C.waiting&(1u<<i)) && C.players[i].teleport==TELE_HIDDEN) {
        Player *p=&C.players[i];p->teleport=TELE_NONE;
        C.transport&=(uint8_t)~(1u<<i);
        personal_set(p,A_obj_y,C.exit_y[i]);personal_set(p,Z_out_of_screen,C.exit_out[i]);
        if(i==C.current)project(p);
    }
    C.waiting=0;
}
static void follow_partner(void) {
    if(!C.follow)return;
    /* Native scrolling owns movement, ladder attachment and animation. Only
     * those fields follow it; each seat retains HP, inventory and palette. */
    static const uint16_t fields[]={Z_status,Z_ladder,Z_out_of_screen,Z_toward,
        A_obj_ptr,A_obj_flag,A_obj_screen,A_obj_x,A_obj_xfrac,A_obj_y,A_obj_yfrac,
        A_xspd,A_xspd_frac,A_yspd,A_yspd_frac,A_anim_lo,A_anim_hi};
    for(int seat=0;seat<seats();seat++)if(C.follow&(1u<<seat)) {
        Player *p=&C.players[seat];if(p->dead)continue;
        for(int i=0;i<sizeof fields/sizeof *fields;i++)personal_set(p,fields[i],RAM(fields[i]));
        personal_set(p,Z_hit_type,RAM(Z_hit_type));personal_set(p,Z_timer,RAM(Z_timer));
    }
}
static int transition_begin(uint16_t addr) {
    if(!s_on || !C.initialized || C.wiping || cyc_mod_isolated())return 0;
    int stopper=mm2_coop_stop_owner();
    if(stopper>=0) {
        personal_set(&C.players[stopper],A_obj_flag+2,0);
        if(stopper==C.current)POKE(A_obj_flag+2,0);
        mm2_coop_stop_cancel(stopper);
    }
    int door=addr==0x8EDD || addr==0x8F39,joined=0,in_flight=0;
    for(int other=0;other<seats();other++) {
        Player *p=&C.players[other];
        if(other==C.anchor || p->dead)continue;
        if(door && !(C.withdrawn&(1u<<other)) && !(C.transport&(1u<<other))) {
            if(C.follow&(1u<<other))continue;
            uint8_t saved[2048];memcpy(saved,mm2_bp_ram,sizeof saved);int owner=C.current;
            C.current=(uint8_t)other;project(p);clear_combat(other);capture(p);
            restore_ram(saved,0);C.current=(uint8_t)owner;mm2_slide_select_context();
            C.follow|=(uint8_t)(1u<<other);joined=1;continue;
        }
        if(door && ((C.withdrawn&(1u<<other)) || p->teleport==TELE_HIDDEN))continue;
        if(!(C.transport&(1u<<other)))start_departure(other);
        if(p->teleport!=TELE_HIDDEN)in_flight=1;
    }
    if(joined) {
        follow_partner();
        /* Door opening reuses the preceding OAM page for several NMIs.
         * Draw the paired entry pose once before entering that script,
         * then return here with the original native continuation. */
        CycModRegs r;cyc_mod_regs(&r);
        if(r.s<4){C.failures++;return 0;}
        uint8_t sp=(uint8_t)(r.s-4);
        const uint16_t routines[]={0xCC77,addr};
        for(int i=0;i<2;i++) {
            unsigned next=routines[i]-1;
            POKE((uint16_t)(0x100|(uint8_t)(sp+1+i*2)),(uint8_t)next);
            POKE((uint16_t)(0x100|(uint8_t)(sp+2+i*2)),(uint8_t)(next>>8));
        }
        r.s=sp;cyc_mod_set_regs(&r);return 1;
    }
    if(!in_flight)return 0;
    /* An arrival already in flight finishes before this new departure.
     * Never leave a materializing partner in the previous run.
     * Draw and wait using the game's normal routines, then revisit this
     * entry. The door itself begins only after the partner's beam has left.
     * These guest return frames survive ordinary save/load with the CPU. */
    CycModRegs r;cyc_mod_regs(&r);
    if(r.s<6){C.failures++;return 0;}
    static const uint16_t routines[]={0xCC77,0xC07F}; /* _sprites, _nmi_wait_0e */
    uint8_t sp=(uint8_t)(r.s-6);
    for(int i=0;i<3;i++) {
        unsigned next=(i<2?routines[i]:addr)-1;
        POKE((uint16_t)(0x100|(uint8_t)(sp+1+i*2)),(uint8_t)next);
        POKE((uint16_t)(0x100|(uint8_t)(sp+2+i*2)),(uint8_t)(next>>8));
    }
    r.s=sp;cyc_mod_set_regs(&r);return 1;
}
static int stage_clear(uint16_t addr) {
    if(!s_on || !C.initialized || cyc_mod_isolated())return 0;
    /* Air Shooter storms stop moving before Air Man's death animation.
     * Retire those attacks when the encounter ends. */
    if(RAM(RAM_zcurrent_boss)==1)for(int slot=16;slot<32;slot++)
        if(RAM((uint16_t)(A_obj_ptr+slot))==0x5D)POKE((uint16_t)(A_obj_flag+slot),0);
    C.scene_active=1;
    return transition_begin(addr);
}
static int pickup_hook(uint16_t addr) {
    (void)addr;if(!s_on || !C.initialized || cyc_mod_isolated())return 0;
    if(RAM(0xAD)>=0x7C){C.scene_active=1;return transition_begin(addr);}
    int handled=collect_pickup();if(handled)capture(&C.players[C.anchor]);return handled;
}
/* At a native frame boundary, the sole accepted special-item contact chooses
 * the native script actor. The pickup and scene scripts still execute once. */
static int scene_frame(uint16_t addr) {
    (void)addr;
    if(!s_on || !C.initialized || C.wiping || C.ai_active || cyc_mod_isolated())return 0;
    C.scene_active=0;
    capture(&C.players[C.anchor]);
    if(leaders()<2 || RAM(0xAD)>=0x7C)return 0;
    for(int other=0;other<seats();other++) {
        Player *p=&C.players[other];
        if(other!=C.anchor && !learner_seat(other) && !p->dead && p->teleport==TELE_NONE && personal(p,0xAD)>=0x7C) {
            change_anchor(other);break;
        }
    }
    return 0;
}
/* Rebase the native source window to another body or a script's entry page.
 * Rebuild both nametables from the stage/shadow tiles with matching streaming
 * cursors; no isolated device state leaks into the common world. */
static void scene_camera(int cam) {
    int old=mm2_coop_native_camera();
    if(old==cam)return;
    mm2_ws_precompose();
    int stage=RAM(Z_stage);
    mm2_world_sync(stage,old);
    /* Streaming runs 128 pixels ahead of the visible right edge. Rebuild
     * its complete rolling window, including those prefetched columns;
     * page-aligned uploads overwrite them with the outgoing left page. */
    uint8_t page[2][1024]={{0}};
    /* The final prefetched column can already be partly streamed. Include
     * that whole column: its completed rows will not be written again as
     * the survivor moves forward. */
    int start=(cam-128+31)&~31;
    for(int c=0;c<64;c++) {
        int wx=start+c*8,nt=(wx>>8)&1,x=(wx>>3)&31;
        for(int y=0;y<30;y++) {
            uint8_t tile,pal;
            if(!mm2_world_shadow_tile(stage,wx,y*8,&tile,&pal))continue;
            page[nt][y*32+x]=tile;
            int at=960+(y/4)*8+x/4,shift=((y/2)&1)*4+((x/2)&1)*2;
            page[nt][at]=(uint8_t)((page[nt][at]&~(3<<shift))|(pal<<shift));
        }
    }
    for(int nt=0;nt<2;nt++)
        if(!cyc_mod_ciram_upload((size_t)nt*1024,page[nt],sizeof page[nt])){C.failures++;return;}
    int delta=(cam>>2)-(old>>2);
    int left=(RAM(0x16)|(RAM(0x17)<<8))+delta;
    int right=(RAM(0x18)|(RAM(0x19)<<8))+delta;
    POKE(0x16,(uint8_t)left);POKE(0x17,(uint8_t)(left>>8));
    POKE(0x18,(uint8_t)right);POKE(0x19,(uint8_t)(right>>8));
    POKE(0x1A,(uint8_t)((RAM(0x1A)+delta)&63));
    POKE(0x1E,0);POKE(Z_scroll_x,(uint8_t)cam);POKE(Z_screen_id,(uint8_t)(cam>>8));
    POKE(0x1B,0);
}
int mm2_coop_dispatch(void) {
    if (!s_on || C.ai_active || s_inside || cyc_mod_isolated() || mm2_coop_menu_active()) return 0;
    addresses();
    /* Only an active team's wipe waits for the native restart. A fresh stage
     * entry has no initialized team and must replace the previous death state. */
    if(C.initialized && C.wiping && !C.restarting)return 0;
    int minimum=C.initialized?2:3;
    if((!C.initialized || !C.players[C.anchor].dead) &&
       (RAM(Z_status)<minimum || RAM(Z_status)>10 || (RAM(Z_time_stopper)&4) || RAM(Z_scroll_dir)))return 0;
    if (!C.initialized || C.stage!=RAM(Z_stage)) {
        initialize_players();
    }
    if(boss_intro()) {
        /* The room upload has finished. Materialize the partner during the
         * native intro so the first inventory open can serve both seats. */
        C.scene_active=0;
        for(int seat=0;seat<seats();seat++)
            if(!(C.learner_rescue&(1u<<seat)) && (C.transport&(1u<<seat)) && !((C.withdrawn|C.waiting)&(1u<<seat)) && C.players[seat].teleport==TELE_HIDDEN)
                C.arrive_pending|=(uint8_t)(1u<<seat);
        /* The native intro controls the anchor and fills the boss bar.
         * Do not run the other controllers independently during that phase. */
        for(int seat=0;seat<seats();seat++) {
            Player *p=&C.players[seat];p->previous=p->held;
            personal_set(p,Z_joy_new,0);
        }
        POKE(Z_joy_held,0);POKE(Z_joy_new,0);POKE(Z_joy_edge,0);
        return 2; /* native scripted motion, without player enhancements */
    }
    follow_partner();C.follow=0;
    for(int seat=0;seat<seats();seat++)if(C.waiting&(1u<<seat)) {
        Player *p=&C.players[seat];int direction=C.exit_direction[seat],y=personal(p,A_obj_y);
        int back=(p->held&(BTN_LEFT|BTN_RIGHT|BTN_A)) ||
            (direction==1?(p->held&BTN_DOWN):(p->held&BTN_UP));
        if(p->dead || (C.withdrawn&(1u<<seat))) {
            finish_wait(seat);continue;
        }
        if(p->teleport!=TELE_HIDDEN && (back || (direction==1?y>20:y<220))) {
            C.waiting&=(uint8_t)~(1u<<seat);continue;
        }
        /* Proceed once no other participant is still on its way. */
        int pending=0;
        for(int other=0;other<seats();other++)
            if(other!=seat && participant(other) && !(C.waiting&(1u<<other)))pending=1;
        if(!pending) {
            personal_set(p,A_obj_screen,C.exit_screen[seat]);personal_set(p,A_obj_y,C.exit_y[seat]);
            personal_set(p,Z_out_of_screen,C.exit_out[seat]);finish_wait(seat);change_anchor(seat);
            scene_camera(RAM(A_obj_screen)*256);POKE(Z_scroll_dir,(uint8_t)direction);C.exit_ready=1;return 1;
        }
    }
    /* A suspended falling body must not own the native controller or its
     * death checks. Keep the partner active while the room waits. */
    if((C.waiting&(1u<<C.anchor)) && C.players[C.anchor].teleport==TELE_HIDDEN) {
        int next=-1;
        for(int seat=0;seat<seats() && next<0;seat++)
            if(seat!=C.anchor && !C.players[seat].dead && !(C.transport&(1u<<seat)))next=seat;
        for(int seat=0;seat<seats() && next<0;seat++)if(seat!=C.anchor)next=seat;
        change_anchor(next);
    }
    unsigned requests=0;
    for(int seat=0;seat<seats();seat++) {
        Player *candidate=&C.players[seat];
        if(!candidate->dead && !((C.transport|C.withdrawn)&(1u<<seat)) &&
           personal(candidate,Z_weapon)==6 && personal(candidate,0xA1) &&
           (candidate->held&~candidate->previous&BTN_B) &&
           !(personal(candidate,A_obj_flag+2)&OBJ_EXISTS))requests|=1u<<seat;
    }
    mm2_coop_stop_request(requests);
    for(int seat=0;seat<seats();seat++)if(!(C.learner_rescue&(1u<<seat)) && (C.transport&(1u<<seat)) && !((C.withdrawn|C.waiting)&(1u<<seat)) && C.players[seat].teleport==TELE_HIDDEN)
        C.arrive_pending|=(uint8_t)(1u<<seat);
    CycModRegs original;cyc_mod_regs(&original);
    /* Every non-anchor seat runs its own controller in turn, each from the
     * same native machine state; only personal/shared results are kept. */
    for(int other=0;other<seats();other++) {
        if(other==C.anchor)continue;
        int lead=0,winner=other;uint8_t scroll=0;
        run_partner(other,&original,&lead,&winner,&scroll);
        if(team_unavailable()) {
            begin_wipe();POKE(A_obj_hp,0);POKE(Z_status,C.players[C.anchor].cause);
            return enter_native_death(&original);
        }
        if(lead) {
            if(winner==other)capture(&C.players[C.anchor]);
            else project(&C.players[winner]);
            change_anchor(winner);
            if(winner!=other)scroll=C.exit_direction[winner];
            scene_camera(RAM(A_obj_screen)*256);POKE(Z_scroll_dir,scroll);C.exit_ready=1;
            return 1; /* this body's controller already ran in the private call */
        }
    }
    return C.players[C.anchor].dead?1:0;
}
static void run_partner(int other,const CycModRegs *native,int *lead_out,int *winner_out,uint8_t *scroll_out) {
    Player *p=&C.players[other];
    uint8_t saved[2048];memcpy(saved,mm2_bp_ram,sizeof saved);
    CycModRegs regs=*native;
    s_stand_triggers=0;
    s_inside=1;C.current=(uint8_t)other;
    project(p);controls(p);
    mm2_coop_stop_controller();
    mm2_slide_select_context();
    int ok=1;uint8_t scroll=0;
    if(!p->dead && !(C.transport&(1u<<other))) {
    mm2_weapons_dispatch();
    mm2_coop_stop_controller();
    if(mm2_bp_player_feature(1))mm2_charge_dispatch();
    int handled=mm2_bp_player_feature(0)?mm2_slide_dispatch():0;
    if(mm2_proto_enabled() && !RAM(Z_weapon) && !mm2_proto_shot_available())
        POKE(Z_joy_new,(uint8_t)(RAM(Z_joy_new)&~BTN_B));
    ok=handled || player_call(0x84F9,&regs,0,&scroll);
    if(mm2_bp_player_feature(0))mm2_slide_after_run();
    if(mm2_bp_player_feature(1))mm2_charge_after_run();
    if(!scroll)limit_shared_player(other);
    }
    int lead=ok && !learner_seat(other) && !p->dead && p->teleport==TELE_NONE && section_exit(scroll,RAM(A_obj_screen));
    int winner=other;
    if(lead && mm2_coop_wait_both()) {
        if(wait_for_partner(other,scroll,&winner))lead=0;
        else finish_wait(other);
    }
    /* Run only the personal projectile pool, not enemies or the frame loop. */
    if(ok && !lead && !(C.transport&(1u<<other)) && (!p->dead || p->ticks) && (mm2_world_ready() || mm2_world_init())) {
        uint16_t trajectory=(uint16_t)(mm2_world_prg_byte(14,0x8188)|(mm2_world_prg_byte(14,0x8189)<<8));
        ok=player_call(trajectory,&regs,1,NULL);
    }
    uint8_t bubble_result[2048];unsigned bubble_slots=0;
    if(ok)for(int k=0;k<16;k++) {
        int slot=16+k;
        if(!(saved[A_obj_flag+slot]&OBJ_EXISTS) && (RAM((uint16_t)(A_obj_flag+slot))&OBJ_EXISTS) &&
           RAM((uint16_t)(A_obj_ptr+slot))==0x0E)bubble_slots|=1u<<k;
    }
    if(bubble_slots)memcpy(bubble_result,mm2_bp_ram,sizeof bubble_result);
    if (ok) {capture(p);C.updates++;} else C.failures++;
    restore_ram(saved,1);
    for(int k=0;k<16;k++)if(bubble_slots&(1u<<k))commit_bubble(k,bubble_result);
    /* The native standing test increments a drop platform's trigger. Keep
     * that shared result from the personal controller, without committing
     * its speculative terrain/camera/stack writes. */
    for(int k=0;k<16;k++)if(s_stand_triggers&(1u<<k)) {
        int slot=16+k;
        if((RAM((uint16_t)(A_obj_flag+slot))&OBJ_EXISTS) && RAM((uint16_t)(A_obj_ptr+slot))==0x13)
            POKE((uint16_t)(A_obj_temp+slot),(uint8_t)(RAM((uint16_t)(A_obj_temp+slot))+1));
    }
    s_stand_triggers=0;C.current=C.anchor;s_inside=0;
    for(int slot=2;slot<=4;slot++)if(s_item_contacts&(1u<<slot))
        POKE((uint16_t)(A_obj_temp+slot),(uint8_t)(RAM((uint16_t)(A_obj_temp+slot))|0x80));
    s_item_contacts=0;
    mm2_coop_stop_restore();mm2_coop_stop_controller();
    mm2_slide_select_context();cyc_mod_set_regs(native);
    *lead_out=lead;*winner_out=winner;*scroll_out=scroll;
}
static void input(void *ctx,uint8_t b[2]) {
    (void)ctx;
    for(int i=0;i<MM2_COOP_SEATS;i++)C.players[i].held=i<seats()?reverse(nes_input_seat(i+1)):0;
    if(s_on) {
        if(C.scene_active || mm2_coop_menu_active()) {
            reset_select();
            for(int seat=0;seat<seats();seat++)C.select_previous[seat]=(uint8_t)((C.players[seat].held&BTN_SELECT)!=0);
        }
        int previous=C.current;
        for(int seat=0;seat<seats();seat++) {
            C.current=(uint8_t)seat;int status=mm2_coop_read(seat,Z_status);
            int blocked=mm2_coop_menu_active() || C.scene_active || !C.initialized || C.wiping || (C.transport&(1u<<seat)) || C.players[seat].dead ||
                status<3 || status>10 || RAM(Z_scroll_dir) || mm2_coop_stop_blocks() ||
                boss_intro() || mm2_scene_get()!=MM2_SCENE_STAGE;
            mm2_weapons_read_input(blocked);
        }
        C.current=(uint8_t)previous;
        /* Character ownership is local to the stage. Global menus always
         * belong to seat one, even when seat two delivered the final shot. */
        uint8_t any=0;for(int seat=0;seat<seats();seat++)if(!learner_seat(seat))any|=nes_input_seat(seat+1);
        b[0]=mm2_scene_get()==MM2_SCENE_OFF?nes_input_seat(1):
            C.wiping&&leaders()>1?any:nes_input_seat(C.anchor+1);
    }
}
static void frame_begin(void *ctx) {
    (void)ctx;
    if(s_on && C.initialized && !C.scene_active && C.stage!=RAM(Z_stage)) {
        C.initialized=C.ai_active=C.ai_depth=0;C.current=C.anchor;mm2_coop_view_reset();
    }
    /* Keep each panel at its native pixel width; SDL scales the final grid. */
    if(s_on && s_view)cyc_video_request_width(view_width());
    if(s_on && C.initialized)for(int i=0;i<s_test_poke_count;i++) {
        if(s_test_pokes[i].frame!=cyc_ring_frame)continue;
        int seat=s_test_pokes[i].seat,addr=s_test_pokes[i].addr,value=s_test_pokes[i].value;
        if(!s_index[addr] || seat>=seats())continue;
        personal_set(&C.players[seat],addr,value);
        if(C.current==seat)POKE((uint16_t)addr,(uint8_t)value);
    }
}
static void draw_person(Player *p,int seat,const CycModRegs *original,int animate) {
    for(int obj=0;obj<16;obj++) {
        if(obj==1)continue; /* the native boss slot is shared */
        if(!(RAM((uint16_t)(A_obj_flag+obj))&OBJ_EXISTS))continue;
        if(obj==0 && RAM(Z_out_of_screen))continue;
        uint8_t oam[256];int n=0;CycModRegs r=*original;
        if(!cyc_mod_isolate_begin()){C.failures++;break;}
        POKE(0x06,0);POKE(Z_sprite_slot,(uint8_t)obj);
        int world=(RAM((uint16_t)(A_obj_screen+obj))<<8)|RAM((uint16_t)(A_obj_x+obj));
        int drawcam=world-128;
        POKE(Z_screen_id,(uint8_t)(drawcam>>8));POKE(Z_scroll_x,(uint8_t)drawcam);
        int ok=cyc_mod_call(animate?0xCDE7:0xCD97,&r);
        if(ok){n=RAM(0x06)/4;memcpy(oam,mm2_bp_ram+A_oam,sizeof oam);capture(p);}
        cyc_mod_isolate_end();project(p);
        if(!ok){C.failures++;continue;}
        int x=(RAM((uint16_t)(A_obj_screen+obj))<<8)|RAM((uint16_t)(A_obj_x+obj));
        if(obj==0)x=mm2_coop_render_x(seat,(RAM(Z_screen_id)<<8)|RAM(Z_scroll_x),RAM(Z_scroll_dir));
        if(obj==0 && mm2_proto_extra(0,bp_rel_x(x)))continue;
        if(obj==0 && mm2_slide_extra(bp_rel_x(x)))continue;
        if(obj && mm2_charge_kind(obj) && mm2_charge_extra(obj,bp_rel_x(x)))continue;
        BP_SET_OBJECT(obj);
        for(int i=0;i<n;i++) {
            int tile=oam[i*4+1],key=-1;
            if(tile>=0x90 && tile<0xA0) {
                key=1088+seat*16+tile-0x90;mm2_tp_define(key,p->chr+(tile-0x90)*16);tile=mm2_tp_id(key);
            }
            int p=BP_WIDE_PART(bp_rel_x(x)+(int)oam[i*4+3]-128,oam[i*4],tile,oam[i*4+2],-1,i);
            if(key>=0 && p>=0)mm2_tp_note(key,-1,p);
        }
        BP_SET_OBJECT(-1);
    }
    mm2_slide_dust_extra();
    capture(p);
}
static int teleport_step(Player *p,int seat,const CycModRegs *original) {
    if(p->teleport==TELE_HIDDEN)return 0;
    if(p->teleport==TELE_OUT && RAM(A_anim_hi)>=3) {
        POKE(A_anim_lo,0);p->beam_y-=8; /* native stage-clear beam speed */
        if(p->beam_y<0){p->teleport=TELE_HIDDEN;POKE(A_obj_flag,0);capture(p);return 0;}
        POKE(A_obj_y,(uint8_t)p->beam_y);
    } else if(p->teleport==TELE_IN) {
        p->beam_y+=16; /* native _megaman_beam_down */
        if(p->beam_y>=p->beam_floor) {
            p->beam_y=p->beam_floor;p->teleport=TELE_OPEN;queue_sound(0x30);
        }
        POKE(A_obj_y,(uint8_t)p->beam_y);POKE(A_anim_lo,0);POKE(A_anim_hi,0);
    } else if(p->teleport==TELE_OPEN) {
        CycModRegs r=*original;POKE(Z_joy_held,0);POKE(Z_joy_new,0);
        if(!player_call(0x84F9,&r,0,NULL)){C.failures++;return 0;}
        if(RAM(Z_status)==3) {
            if(p->arrival_status) {
                POKE(Z_status,p->arrival_status);POKE(Z_ladder,p->arrival_ladder);
                POKE(A_obj_ptr,p->arrival_pointer);POKE(A_anim_lo,0);POKE(A_anim_hi,0);
                POKE(A_yspd,0);POKE(A_yspd_frac,0);p->arrival_status=0;
            }
            p->teleport=TELE_NONE;POKE(Z_invincible,60);p->previous=p->held;
            C.transport&=(uint8_t)~(1u<<seat);C.arrive_pending&=(uint8_t)~(1u<<seat);
            if(C.withdrawn&(1u<<seat)){C.withdrawn&=(uint8_t)~(1u<<seat);C.rejoins[seat]++;}
            else if(!p->arrival_heal)C.arrivals[seat]++;
            reset_select();
        }
    }
    return 1;
}
void mm2_coop_draw(void) {
    if(!s_on || s_inside || cyc_mod_isolated() || mm2_coop_menu_active())return;
    if(!C.initialized && (RAM(A_obj_ptr)!=0x1A || !(RAM(A_obj_flag)&OBJ_EXISTS)))return;
    s_inside=1;int native=C.current;
    uint8_t saved[2048];memcpy(saved,mm2_bp_ram,sizeof saved);
    CycModRegs original;cyc_mod_regs(&original);
    follow_partner();
    if(!C.initialized) {
        /* The native stage-entry beam predates normal player initialization.
         * Mirror that exact frame for the partner; do not advance it twice or
         * overwrite retained inventory while a team restart is in progress. */
        for(int seat=1;seat<seats();seat++) {
            if(seat>1)restore_ram(saved,0);
            Player mirror={0};capture(&mirror);capture_chr(&mirror);
            int x=(RAM(A_obj_screen)<<8)|RAM(A_obj_x);
            /* Seat two beams in on the right, seat three on the left. */
            int dx=seat==1?24:(x-24>=RAM(0x14)*256+8?-24:48);
            POKE(A_obj_screen,(uint8_t)((x+dx)>>8));POKE(A_obj_x,(uint8_t)(x+dx));
            int frame=RAM(A_anim_hi);if(frame && !RAM(A_anim_lo))frame--;
            POKE(A_anim_hi,(uint8_t)frame);POKE(A_anim_lo,1);
            C.current=(uint8_t)seat;capture(&mirror);draw_person(&mirror,seat,&original,0);
        }
    } else {
        if(!C.players[native].dead || C.wiping)capture(&C.players[native]);
        if(native==C.anchor)capture_chr(&C.players[native]);
        for(int seat=0;seat<seats();seat++) {
            Player *p=&C.players[seat];C.current=(uint8_t)seat;
            if(p->blast && !C.wiping) {
                project(p);CycModRegs r=original;
                if(player_call(NATIVE_EXPLOSION,&r,0,NULL)) {p->blast=0;p->ticks=160;capture(p);}
                else {p->blast=0;C.failures++;}
            }
            if((seat==native && (!p->dead || C.wiping)) || (p->dead && !p->ticks))continue;
            project(p);
            if((C.transport&(1u<<seat)) && !teleport_step(p,seat,&original))continue;
            draw_person(p,seat,&original,1);
        }
    }
    restore_ram(saved,1);C.current=(uint8_t)native;
    if(C.initialized && (!C.players[native].dead || C.wiping))capture(&C.players[native]);
    mm2_coop_hud_capture();s_inside=0;
    mm2_slide_select_context();cyc_mod_set_regs(&original);
}
static void change_anchor(int next) {
    if(learner_seat(next))return;
    /* Preserve this frame before selecting the next actor's mutable CHR. */
    mm2_ws_precompose();
    C.anchor=C.current=(uint8_t)next;project(&C.players[next]);
    /* The survivor may be many pages from the previous owner. Native
     * movement and _check_scroll must use its source page immediately. */
    int cam=((RAM(A_obj_screen)<<8)|RAM(A_obj_x))-127;
    int left=RAM(0x14)*256,right=RAM(0x15)*256;
    if(cam<left)cam=left;if(cam>right)cam=right;
    scene_camera(cam);
    for(int i=0;i<256;i++)mm2_tp_native_poke((uint16_t)(0x900+i),C.players[next].chr[i]);
    mm2_slide_select_context();C.handoffs++;
}
static void revive_player(int seat,int x,int y,int heal) {
    uint8_t saved[2048];memcpy(saved,mm2_bp_ram,sizeof saved);
    Player old=C.players[seat];
    C.current=(uint8_t)seat;
    clear_combat(seat);
    POKE(A_obj_ptr,0x1A);POKE(A_obj_flag,(uint8_t)(OBJ_EXISTS|(RAM(A_obj_flag)&OBJ_FACING_RIGHT)));
    int beam_start=y<36?y-16:20;if(beam_start<-8)beam_start=-8;
    POKE(A_obj_screen,(uint8_t)(x>>8));POKE(A_obj_x,(uint8_t)x);POKE(A_obj_y,(uint8_t)beam_start);
    POKE(A_obj_xfrac,0);POKE(A_obj_yfrac,0);POKE(A_anim_lo,0);POKE(A_anim_hi,0);
    POKE(A_xspd,0);POKE(A_xspd_frac,0);POKE(A_yspd,0);POKE(A_yspd_frac,0);
    POKE(Z_status,0);POKE(Z_ladder,0);POKE(Z_out_of_screen,0);POKE(Z_invincible,0);
    POKE(A_obj_hp,(uint8_t)(heal?28:personal(&old,A_obj_hp)));
    POKE(Z_weapon,heal?0:(uint8_t)personal(&old,Z_weapon));
    for(int a=0x9C;a<=0xA6;a++)POKE((uint16_t)a,(uint8_t)personal(&old,a));
    mm2_weapons_refresh_graphics();
    Player *p=&C.players[seat];p->dead=p->blast=p->ticks=p->cause=p->arrival_status=0;p->previous=p->held;
    p->teleport=TELE_IN;p->arrival_heal=(uint8_t)heal;p->beam_y=(int16_t)beam_start;p->beam_floor=(int16_t)y;
    C.transport|=(uint8_t)(1u<<seat);
    capture(p);restore_ram(saved,0);C.current=C.anchor;mm2_slide_select_context();
    if(heal){C.revivals[seat]++;C.revive_pending&=(uint8_t)~(1u<<seat);}
    C.arrive_pending&=(uint8_t)~(1u<<seat);reset_select();
}
static int living_visible(int seat) {
    Player *p=&C.players[seat];
    if(p->dead || (C.transport&(1u<<seat)) || !(personal(p,A_obj_flag)&OBJ_EXISTS) || !personal(p,A_obj_hp))return 0;
    int y=personal(p,A_obj_y)+(int8_t)personal(p,Z_out_of_screen)*256;
    if(y+12<=0 || y-20>=240)return 0;
    int x=(personal(p,A_obj_screen)<<8)|personal(p,A_obj_x),left,right;
    if(!s_independent)mm2_game_view(&left,&right);
    else {
        left=x-128;int lo=RAM(0x14)*256,hi=RAM(0x15)*256;
        if(left<lo)left=lo;if(left>hi)left=hi;right=left+255;
    }
    return x+12>left && x-12<=right;
}
static void select_tick(void) {
    int status=personal(&C.players[C.anchor],Z_status);
    int gameplay=!mm2_coop_menu_active() && !C.scene_active && mm2_scene_get()==MM2_SCENE_STAGE && status>=2 && status<=10 &&
        !C.wiping && !(C.transport&~C.withdrawn) && !RAM(Z_scroll_dir) &&
        !(RAM(Z_time_stopper)&4) && !RAM(0xBD) && !boss_intro() && !(RAM(Z_boss_ai)&0x80);
    for(int seat=0;seat<seats();seat++) {
        Player *p=&C.players[seat];int held=(p->held&BTN_SELECT)!=0,fresh=held&&!C.select_previous[seat];
        if(!learner_seat(seat) && leaders()<2){C.select_hold[seat]=0;continue;}
        C.select_previous[seat]=(uint8_t)held;
        if(!gameplay || p->dead || (p->teleport!=TELE_NONE && p->teleport!=TELE_HIDDEN)) {
            C.select_hold[seat]=0;continue;
        }
        if(!held){C.select_armed[seat]=1;C.select_hold[seat]=0;}
        /* Withdrawing or rejoining needs a living partner on screen. */
        int partner=-1;
        for(int other=0;other<seats() && partner<0;other++)
            if(other!=seat && living_visible(other) && !(seat==C.anchor && learner_seat(other)))partner=other;
        if(partner<0){C.select_hold[seat]=0;continue;}
        if(C.withdrawn&(1u<<seat)) {
            int x,y;
            if(fresh && C.select_armed[seat] && safe_position(&x,&y))revive_player(seat,x,y,0);
            continue;
        }
        int own_status=personal(p,Z_status);
        if(own_status<2 || own_status>10 || !personal(p,A_obj_hp)){C.select_hold[seat]=0;continue;}
        if(held && C.select_armed[seat] && ++C.select_hold[seat]>=90) {
            C.withdrawn|=(uint8_t)(1u<<seat);C.withdrawals[seat]++;
            start_departure(seat);
            if(seat==C.anchor)change_anchor(partner);
        }
    }
}
void mm2_coop_tick(void) {
    if(!s_on || !C.initialized || C.ai_active || mm2_coop_menu_active())return;
    mm2_coop_stop_tick();
    for(int seat=0;seat<seats();seat++)if(C.players[seat].ticks && !--C.players[seat].ticks)
        for(int slot=2;slot<16;slot++)personal_set(&C.players[seat],A_obj_flag+slot,0);
    if(C.wiping || C.scene_active)return;
    uint8_t saved[2048];memcpy(saved,mm2_bp_ram,sizeof saved);
    for(int other=0;other<seats();other++) {
        if(other==C.anchor)continue;
        C.current=(uint8_t)other;project(&C.players[other]);
        if(!(C.transport&(1u<<other))) {
            if(mm2_bp_player_feature(0))mm2_slide_frame_end();
            if(mm2_bp_player_feature(1))mm2_charge_frame_end();
        }
        capture(&C.players[other]);restore_ram(saved,1);memcpy(saved,mm2_bp_ram,sizeof saved);
    }
    C.current=C.anchor;mm2_slide_select_context();
    if(mm2_bp_pass_done() && mm2_scene_get()==MM2_SCENE_STAGE) {
        if(C.players[C.anchor].dead) {
            for(int other=0;other<seats();other++)
                if(other!=C.anchor && !learner_seat(other) && !C.players[other].dead && !(C.transport&(1u<<other))) {change_anchor(other);break;}
        }
        if(!C.players[C.anchor].dead)capture(&C.players[C.anchor]);
    }
    select_tick();
    if(!mm2_bp_pass_done() || mm2_scene_get()!=MM2_SCENE_STAGE)return;
    if(RAM(Z_scroll_dir) || RAM(Z_time_stopper))return;
    /* Learners keep full health. A fall, or two seconds off the shared
     * screen, brings them back beside the anchor (player two on its
     * right, player three on its left). */
    for(int seat=1;seat<seats();seat++) {
        if(!learner_seat(seat) || C.players[C.anchor].dead || (C.withdrawn&(1u<<seat)))continue;
        Player *p=&C.players[seat];unsigned bit=1u<<seat;
        personal_set(p,A_obj_hp,28);
        if(!(C.learner_rescue&bit) && !C.transport) {
            if(s_independent || living_visible(seat))C.learner_away[seat]=0;
            else if(C.learner_away[seat]<120)C.learner_away[seat]++;
            int below=personal(p,A_obj_y)+(int8_t)personal(p,Z_out_of_screen)*256>=240;
            if(below || C.learner_away[seat]>=120) {
                uint8_t before[2048];memcpy(before,mm2_bp_ram,sizeof before);
                C.current=(uint8_t)seat;project(p);death_hook(NATIVE_DEATH);
                restore_ram(before,0);C.current=C.anchor;mm2_slide_select_context();
            }
        }
        int x,y;
        if((C.learner_rescue&bit) && (seat==2?safe_position_left(&x,&y):safe_position(&x,&y))) {
            revive_player(seat,x,y,0);C.learner_rescue&=(uint8_t)~bit;C.learner_away[seat]=0;
        }
    }
    int checkpoint=C.checkpoint;
    for(int seat=0;seat<seats();seat++)if(!learner_seat(seat) && !C.players[seat].dead && !(C.transport&(1u<<seat))) {
        int pos=(personal(&C.players[seat],A_obj_screen)<<8)|personal(&C.players[seat],A_obj_x);
        int reached=checkpoint_at(pos);if(reached>checkpoint)checkpoint=reached;
    }
    if(checkpoint>C.checkpoint) {
        C.checkpoint=(uint8_t)checkpoint;
        for(int seat=0;seat<seats();seat++)if(C.players[seat].dead)C.revive_pending|=(uint8_t)(1u<<seat);
    }
    /* A room handoff uses the leader's exact entry position even on a ladder
     * or in midair. Only death recovery and explicit Select rejoin need a
     * grounded safe-position search. Store the entry pose through the beam. */
    if(C.arrive_pending && !C.players[C.anchor].dead) {
        int x=(RAM(A_obj_screen)<<8)|RAM(A_obj_x),y=RAM(A_obj_y);
        int status=RAM(Z_status),ladder=RAM(Z_ladder),pointer=RAM(A_obj_ptr);
        for(int seat=0;seat<seats();seat++) {
            Player *p=&C.players[seat];
            if(!(C.arrive_pending&(1u<<seat)) || (C.withdrawn&(1u<<seat)) || p->dead || p->teleport!=TELE_HIDDEN)continue;
            revive_player(seat,x,y,0);
            p->arrival_status=(uint8_t)((status==9 || status==10 || status==6)?status:3);
            p->arrival_ladder=(uint8_t)ladder;p->arrival_pointer=(uint8_t)pointer;
        }
    }
    int x=0,y=0;
    if(C.revive_pending && safe_position(&x,&y)) {
        for(int seat=0;seat<seats();seat++) {
            if((C.revive_pending&(1u<<seat)) && C.players[seat].dead)revive_player(seat,x,y,1);
        }
    }
}
static void state_loaded(void *ctx) {
    (void)ctx;
    /* A paused load presents before frame_begin; restore the seat layout now. */
    if(s_on&&s_view)cyc_video_request_width(view_width());
}
static void power(void *ctx) {(void)ctx;memset(&C,0,sizeof C);s_item_contacts=0;mm2_coop_weapons_reset();addresses();mm2_coop_view_reset();state_loaded(NULL);}
static bool option(void *ctx,const char *name,const char *value) {
    (void)ctx;
    if(!strcmp(name,"--coop-test-poke")) {
        unsigned frame,addr,byte;int player,n=0;
        if(s_test_poke_count>=32 || sscanf(value,"%u:%d:%x:%x%n",&frame,&player,&addr,&byte,&n)!=4 || value[n] ||
           player<1 || player>MM2_COOP_SEATS || addr>=2048 || byte>255)return false;
        addresses();if(!s_index[addr])return false;
        int i=s_test_poke_count++;s_test_pokes[i].frame=frame;s_test_pokes[i].seat=(uint8_t)(player-1);
        s_test_pokes[i].addr=(uint16_t)addr;s_test_pokes[i].value=(uint8_t)byte;return true;
    }
    if(mm2_net_locked())return false;
    if(!strcmp(name,"--coop-separate-etanks")) {
        if(strcmp(value,"on") && strcmp(value,"off"))return false;
        s_separate_etanks=!strcmp(value,"on");return true;
    }
    if(!strcmp(name,"--coop-wait-both")) {
        if(strcmp(value,"on") && strcmp(value,"off"))return false;
        s_wait_both=!strcmp(value,"on");return true;
    }
    if(!strcmp(name,"--coop-learner")) {
        unsigned mask=!strcmp(value,"p2")?2u:!strcmp(value,"p3")?4u:!strcmp(value,"both")?6u:0u;
        if(!mask && strcmp(value,"off"))return false;
        mm2_coop_set_learner(mask,s_learner_health);return true;
    }
    if(!strcmp(name,"--coop-learner-health")) {
        if(strcmp(value,"on") && strcmp(value,"off"))return false;
        s_learner_health=!strcmp(value,"on");return true;
    }
    if(!strcmp(name,"--coop-players")) {
        if(strcmp(value,"2") && strcmp(value,"3"))return false;
        s_players=value[0]-'0';if(s_view==4 && s_players<3)s_view=2;
        if(s_on&&s_view)cyc_video_request_width(view_width());return true;
    }
    if(!strcmp(name,"--coop-p1") || !strcmp(name,"--coop-p2") || !strcmp(name,"--coop-p3")) {
        int character=mm2_character_parse(value);if(character<0)return false;
        static int second_named;
        s_chars[name[8]-'1']=(uint8_t)character;
        if(name[8]=='2')second_named=1;
        if(!second_named)s_chars[1]=(uint8_t)mm2_coop_second_character(NULL,s_chars[0]);
        return true;
    }
    if(!strcmp(name,"--coop-view")) {
        s_view=!strcmp(value,"split")?1:!strcmp(value,"p1")?2:!strcmp(value,"p2")?3:!strcmp(value,"p3")?4:0;
        if(s_view==4 && s_players<3)s_view=2;
        s_independent=s_view!=0;
        if(s_view)cyc_video_request_width(view_width());return true;
    }
    if(strcmp(name,"--coop"))return false;
    s_on=strcmp(value,"off") && strcmp(value,"0");
    nes_mod_set_function_hook_enabled("mm2.coop.item-ride",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.block-screen",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.fish-palette",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.menu",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.death",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.restart",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.boss-contact",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.weapon-enemy",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.weapon-boss",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.pickup",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.tank-reset",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.scene-frame",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.scene-frame-wily",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.stage-clear",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.scroll-start",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.scroll-end",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.boss-ai-begin",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.boss-ai-end",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.metal-shot-input",s_on);
    mm2_bp_refresh_hooks();mm2_ws_refresh();return true;
}
static int json_seat_three(char *out,int cap);
int mm2_coop_json(char *out,int cap) {
    int x=0,y=0,hp=0,status=0;
    for(int i=0;i<s_count;i++) {
        int a=s_addr[i],v=C.players[1].ram[i];
        if(a==A_obj_x)x|=v;if(a==A_obj_screen)x|=v<<8;
        if(a==A_obj_y)y=v;if(a==A_obj_hp)hp=v;if(a==Z_status)status=v;
    }
    int shots=0,shot=0;for(int i=2;i<16;i++) {
        int flag=mm2_coop_read(1,(uint16_t)(A_obj_flag+i));shots+=(flag&OBJ_EXISTS)!=0;
        if(i<10 && (flag&OBJ_EXISTS))shot=i;
    }
    int w0=mm2_coop_read(0,Z_weapon),w1=mm2_coop_read(1,Z_weapon);
    int e0=w0>0&&w0<12?mm2_coop_read(0,(uint16_t)(0x9B+w0)):0;
    int e1=w1>0&&w1<12?mm2_coop_read(1,(uint16_t)(0x9B+w1)):0;
    int n=snprintf(out,cap,"\"coop\":{\"on\":%d,\"updates\":%llu,\"failures\":%llu,\"p2\":[%d,%d,%d,%d],\"charge\":%d,\"shots\":%d,\"weapon\":%d,\"palette\":[%d,%d,%d],\"anchor\":%d,\"alive\":[%d,%d],\"hp\":[%d,%d],\"weapons\":[%d,%d],\"ammo\":[%d,%d],\"held\":[%d,%d],\"charges\":[%d,%d],\"checkpoint\":%d,\"wiping\":%d,\"deaths\":[%llu,%llu],\"revivals\":[%llu,%llu],\"handoffs\":%llu,\"wipes\":%llu,\"contacts\":[%llu,%llu],\"hits\":[%llu,%llu],\"pickups\":[%llu,%llu],\"kills\":[%llu,%llu],\"p2_shot\":[%d,%d,%d,%d],\"transport\":%d,\"arrivals\":[%llu,%llu]}",
        s_on,(unsigned long long)C.updates,(unsigned long long)C.failures,x,y,hp,status,mm2_charge_counter_for(1),shots,
        w1,mm2_coop_read(1,A_palette+0x11),mm2_coop_read(1,A_palette+0x12),mm2_coop_read(1,A_palette+0x13),
        C.anchor,C.initialized&&!C.players[0].dead,C.initialized&&!C.players[1].dead,
        mm2_coop_read(0,A_obj_hp),mm2_coop_read(1,A_obj_hp),w0,w1,e0,e1,C.players[0].held,C.players[1].held,
        mm2_charge_counter_for(0),mm2_charge_counter_for(1),C.checkpoint,C.wiping,
        (unsigned long long)C.deaths[0],(unsigned long long)C.deaths[1],(unsigned long long)C.revivals[0],(unsigned long long)C.revivals[1],
        (unsigned long long)C.handoffs,(unsigned long long)C.wipes,
        (unsigned long long)C.contacts[0],(unsigned long long)C.contacts[1],(unsigned long long)C.hits[0],(unsigned long long)C.hits[1],
        (unsigned long long)C.pickups[0],(unsigned long long)C.pickups[1],(unsigned long long)C.kills[0],(unsigned long long)C.kills[1],
        shot?mm2_coop_read(1,(uint16_t)(A_obj_flag+shot)):0,shot?((mm2_coop_read(1,(uint16_t)(A_obj_screen+shot))<<8)|mm2_coop_read(1,(uint16_t)(A_obj_x+shot))):0,
        shot?mm2_coop_read(1,(uint16_t)(A_obj_y+shot)):0,shot?mm2_coop_read(1,(uint16_t)(A_wcoll_index+shot)):0,
        C.transport,(unsigned long long)C.arrivals[0],(unsigned long long)C.arrivals[1]);
    if(n<=0 || n>=cap)return n;
    int base=n-1;
    n=snprintf(out+base,cap-base,",\"positions\":[[%d,%d],[%d,%d]],\"ai\":[%d,%d,%d],\"scene_active\":%d,\"teleport\":[[%d,%d,%d],[%d,%d,%d]],\"withdrawn\":%d,\"select_hold\":[%d,%d],\"select_armed\":[%d,%d],\"withdrawals\":[%llu,%llu],\"rejoins\":[%llu,%llu],\"present\":[%d,%d],\"wait_both\":%d,\"waiting\":%d,\"follow\":%d,\"separate_etanks\":%d,\"etanks\":[%d,%d]}",
        (mm2_coop_read(0,A_obj_screen)<<8)|mm2_coop_read(0,A_obj_x),mm2_coop_read(0,A_obj_y),
        (mm2_coop_read(1,A_obj_screen)<<8)|mm2_coop_read(1,A_obj_x),mm2_coop_read(1,A_obj_y),C.ai_active,C.ai_seat,C.ai_depth,C.scene_active,
        C.players[0].teleport,C.players[0].beam_y,C.players[0].beam_floor,C.players[1].teleport,C.players[1].beam_y,C.players[1].beam_floor,
        C.withdrawn,C.select_hold[0],C.select_hold[1],C.select_armed[0],C.select_armed[1],
        (unsigned long long)C.withdrawals[0],(unsigned long long)C.withdrawals[1],(unsigned long long)C.rejoins[0],(unsigned long long)C.rejoins[1],
        C.initialized&&!C.players[0].dead&&!(C.transport&1)&&(mm2_coop_read(0,A_obj_flag)&OBJ_EXISTS)!=0,
        C.initialized&&!C.players[1].dead&&!(C.transport&2)&&(mm2_coop_read(1,A_obj_flag)&OBJ_EXISTS)!=0,s_wait_both,C.waiting,C.follow,s_separate_etanks,mm2_coop_read(0,0xA7),mm2_coop_read(1,0xA7));
    if(n<=0 || n>=cap-base)return base+n;
    base+=n-1;
    return base+json_seat_three(out+base,cap-base);
}
/* Seat three and the roster, appended to the co-op JSON object. */
static int json_seat_three(char *out,int cap) {
    const Player *p=&C.players[2];
    int w=mm2_coop_read(2,Z_weapon);
    return snprintf(out,(size_t)cap,",\"players\":%d,\"characters\":[%d,%d,%d],\"learners\":%d,\"learner_rescue\":%d,\"learner_away\":[%d,%d,%d],\"p3\":{\"alive\":%d,\"present\":%d,\"x\":%d,\"y\":%d,\"hp\":%d,\"status\":%d,\"weapon\":%d,\"ammo\":%d,\"held\":%d,\"charge\":%d,\"teleport\":%d,\"deaths\":%llu,\"revivals\":%llu,\"contacts\":%llu,\"hits\":%llu,\"kills\":%llu,\"arrivals\":%llu,\"etanks\":%d}}",
        s_players,s_chars[0],s_chars[1],s_chars[2],(int)learner_mask(),C.learner_rescue,C.learner_away[0],C.learner_away[1],C.learner_away[2],
        C.initialized&&s_players>2&&!p->dead,mm2_coop_view_present(2),
        (mm2_coop_read(2,A_obj_screen)<<8)|mm2_coop_read(2,A_obj_x),mm2_coop_read(2,A_obj_y),mm2_coop_read(2,A_obj_hp),mm2_coop_read(2,Z_status),
        w,w>0&&w<12?mm2_coop_read(2,(uint16_t)(0x9B+w)):0,p->held,mm2_charge_counter_for(2),p->teleport,
        (unsigned long long)C.deaths[2],(unsigned long long)C.revivals[2],(unsigned long long)C.contacts[2],(unsigned long long)C.hits[2],
        (unsigned long long)C.kills[2],(unsigned long long)C.arrivals[2],mm2_coop_read(2,0xA7));
}
static int get(uint8_t *out,int cap) {if(cap<sizeof C)return -1;memcpy(C.magic,"CO32",4);C.pad=(uint8_t)s_on;C.simulation=(uint8_t)s_independent;C.roster=(uint8_t)packed_roster();C.wait_mode=(uint8_t)s_wait_both;C.tank_mode=(uint8_t)s_separate_etanks;C.learner_mode=(uint8_t)learner_mask();memcpy(out,&C,sizeof C);return sizeof C;}
static int valid(const uint8_t *in,int len) {
    if(!len)return !s_on;
    if(!in || len!=sizeof C)return 0;
    Coop next;memcpy(&next,in,sizeof next);
    unsigned mask=seat_mask(),outside=~mask&0xFFu;
    if(memcmp(next.magic,"CO32",4)||next.initialized>1||next.anchor>=seats()||next.ai_active>1||next.ai_seat>=seats()||next.ai_depth>32||
       (next.withdrawn&outside)||next.withdrawn==mask||
       next.learner_mode!=learner_mask()||(next.learner_rescue&~learner_mask())||
       (learner_mask()&(1u<<next.anchor))||
       (!next.ai_active && next.ai_depth)||
       next.current!=(next.ai_active?next.ai_seat:next.anchor)||next.pad!=s_on||next.simulation!=s_independent||next.roster!=packed_roster()||next.wait_mode!=s_wait_both||next.tank_mode!=s_separate_etanks||next.tanks_initialized>1||
       (next.follow&outside)||(next.waiting&outside)||next.waiting==mask||next.exit_ready>1||
       next.scene_active>1||next.wiping>1||next.restarting>1||next.checkpoint>5||(next.revive_pending&outside)||(next.transport&outside)||(next.arrive_pending&outside))return 0;
    for(int i=0;i<MM2_COOP_SEATS;i++) {
        if(next.waiting&(1u<<i)) {
            if(next.exit_direction[i]!=1 && next.exit_direction[i]!=3)return 0;
            if(next.players[i].teleport==TELE_HIDDEN) {
                int status=personal(&next.players[i],Z_status);
                if(next.exit_direction[i]!=3 || !(next.transport&(1u<<i)) || status==9 || status==10)return 0;
            } else if(next.players[i].teleport!=TELE_NONE || (next.transport&(1u<<i)))return 0;
        }
        if(next.learner_away[i]>120)return 0;
        if(next.select_hold[i]>90 || next.select_armed[i]>1 || next.select_previous[i]>1)return 0;
        Player *p=&next.players[i];
        if(s_separate_etanks && next.tanks_initialized && personal(p,0xA7)>4)return 0;
        if(p->dead>1 || p->blast>1 || p->ticks>160 || p->teleport>TELE_OPEN || p->arrival_heal>1 ||
           (p->arrival_status && p->arrival_status!=3 && p->arrival_status!=6 && p->arrival_status!=9 && p->arrival_status!=10) ||
           p->beam_y < -8 || p->beam_y>239 || p->beam_floor<0 || p->beam_floor>239)return 0;
    }
    return 1;
}
static int set(const uint8_t *in,int len) {if(!valid(in,len))return 0;if(len)memcpy(&C,in,sizeof C);else memset(&C,0,sizeof C);mm2_slide_select_context();return 1;}
void mm2_coop_register(void) {
    mm2_coop_menu_register();
    mm2_coop_weapons_register();
    if(!nes_mod_register_function_entry_plugin("mm2.coop.item-ride",0x8CF4,item_ride) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.block-screen",0xCBBD,block_screen) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.death",NATIVE_DEATH,death_hook) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.restart",0x80AB,restart_hook) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.boss-contact",CONTACT_BOSS,boss_contact) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.weapon-enemy",WEAPON_ENEMY,weapon_collision) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.weapon-boss",WEAPON_BOSS,weapon_collision) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.pickup",PICKUP,pickup_hook) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.tank-reset",0xC1BC,tank_reset) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.scene-frame",0x8171,scene_frame) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.scene-frame-wily",0x8226,scene_frame) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.stage-clear",0xC1F0,stage_clear) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.scroll-start",0x8EDD,transition_begin) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.scroll-end",0x8F39,transition_begin) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.boss-ai-begin",0xC5A9,boss_ai_begin) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.boss-ai-end",0xC5BA,boss_ai_end) ||
       !nes_mod_register_function_entry_plugin("mm2.coop.metal-shot-input",0x8B38,metal_shot_input)) {
        fputs("Co-op hook registration failed\n",stderr);exit(1);
    }
    nes_mod_set_function_hook_enabled("mm2.coop.death",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.item-ride",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.restart",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.boss-contact",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.weapon-enemy",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.weapon-boss",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.pickup",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.tank-reset",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.scene-frame",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.scene-frame-wily",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.stage-clear",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.scroll-start",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.scroll-end",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.boss-ai-begin",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.boss-ai-end",s_on);
    nes_mod_set_function_hook_enabled("mm2.coop.metal-shot-input",s_on);
    nes_mod_register_savestate_hook("mm2.coop",get,set);nes_mod_register_savestate_validator("mm2.coop",valid);
    mm2_coop_view_register();
}
const CycHostExtras *mm2_coop_extras(void) {
    static const CycHostOption opts[]={{"--coop",true,"on|off: simultaneous two- or three-player play"},
        {"--coop-players",true,"2|3: co-op seats (default 2)"},
        {"--coop-view",true,"shared|split|p1|p2|p3: co-op display"},
        {"--coop-p1",true,"megaman|protoman|bass: player one's character"},
        {"--coop-p2",true,"megaman|protoman|bass: player two's character (default: player one's partner)"},
        {"--coop-p3",true,"megaman|protoman|bass: player three's character"},
        {"--coop-learner",true,"off|p2|p3|both: learner seats (no health loss, rescued beside the leader)"},
        {"--coop-learner-health",true,"on|off: show the learners' health bars (default off)"},
        {"--coop-wait-both",true,"on|off: wait for both players at room transitions (default off)"},
        {"--coop-separate-etanks",true,"on|off: per-player E-tanks (default on)"},
        {"--coop-test-poke",true,"QA FRAME:PLAYER:ADDR_HEX:BYTE_HEX: set one personal RAM field"}};
    static const CycHostExtras e={.power_on=power,.frame_begin=frame_begin,.state_loaded=state_loaded,.input=input,.option=option,.options=opts,.option_count=sizeof opts/sizeof *opts};return &e;
}
