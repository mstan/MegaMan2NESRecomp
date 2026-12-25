/* Host-sealed simulation choices; per-peer presentation remains local. */
#include "mm2_net.h"
#include "mm2_coop.h"
#include "mm2_proto.h"
#include "mm2_bp.h"
#include "mm2_ws.h"
#include "mm2_weapons.h"
#include "mm2_slowdown.h"
#include "cyc_core.h"
#include "cyc_video.h"
#include "cyc_session.h"
#include "mod_runtime.h"
#include "cyc_widescreen.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static int s_sealed,s_applying,s_width=256;
static unsigned s_cli;
int mm2_net_locked(void){return s_sealed&&!s_applying;}
int mm2_net_sealed(void){return s_sealed;}
int mm2_net_simulation_width(int local){return s_sealed?s_width:local;}
void mm2_net_note_option(const char *name) {
    if(!strcmp(name,"--coop")||!strcmp(name,"--coop-view")||!strcmp(name,"--coop-p1")||!strcmp(name,"--coop-p2")||!strcmp(name,"--coop-p3")||!strcmp(name,"--coop-players")||!strcmp(name,"--coop-learner")||!strcmp(name,"--coop-wait-both")||!strcmp(name,"--coop-separate-etanks"))s_cli|=1u;
    if(!strcmp(name,"--protoman")||!strcmp(name,"--proto-mode"))s_cli|=2u;
    if(!strcmp(name,"--slide")||!strcmp(name,"--charge"))s_cli|=4u;
    if(!strcmp(name,"--weapon-cycle"))s_cli|=8u;
    if(!strncmp(name,"--widescreen",12)||!strcmp(name,"--no-flicker"))s_cli|=16u;
    if(!strcmp(name,"--mm2-slowdown"))s_cli|=32u;
    if(!strcmp(name,"--coop-test-poke")||!strcmp(name,"--mm2bp-toggle"))s_cli|=64u;
}
#ifdef NESRECOMP_NET
#include "cyc_net.h"
#include "nes_netplay.h"
#include "nes_netplay_identity.h"
#include "nes_netplay_seat.h"
#ifdef CYC_WITH_RECOMP_UI
#include "recomp_launcher.h"
#endif
typedef struct {
    int coop,independent,roster,proto,shield,damage,recoil,shots;
    int slide,charge,weapons,wide,spawns,flicker,hud,lines,wait_both,separate_etanks,learner;
} Settings;
static Settings s_offer,s_offline;
static int s_saved;
static unsigned s_offline_learners; /* the room only carries player two's */
static int s_offline_health;
static int s_offline_start,s_offline_set; /* solo choices: never an online simulation input */
static const char PROTO[]="mega-man-2-usa.character.protoman";
static const char COOP[]="mega-man-2-usa.coop";
static int selected(const char *p,const char *f){return nes_mod_feature_selected(p,f)!=0;}
static int option_is(const char *p,const char *f,const char *key,const char *want,const char *def) {
    char value[32];if(!nes_mod_option_value(p,f,key,value,sizeof value))snprintf(value,sizeof value,"%s",def);return !strcmp(value,want);
}
static int character(const char *key,int fallback) {
    char value[16];if(!nes_mod_option_value(COOP,"coop",key,value,sizeof value))return fallback;
    int c=mm2_character_parse(value);return c<0?fallback:c;
}
static Settings current(void) {
    uint8_t proto[5];mm2_proto_settings(proto);
    Settings c={mm2_coop_enabled(),mm2_coop_independent(),mm2_coop_roster(),proto[0],proto[1],proto[2],proto[3],proto[4],
        g_bp.slide,g_bp.charge,mm2_weapons_enabled(),g_mm2_enabled,g_mm2_spawns,g_mm2_flicker_free,g_mm2_hud_edges,(int)mm2_slowdown_lines(),mm2_coop_wait_both(),mm2_coop_separate_etanks(),(mm2_coop_learners()&2)!=0};
    return c;
}
static Settings offer(void) {
    Settings c=current();if(!cyc_session_mods_enabled())return c;
    if(!(s_cli&2)) {
        c.proto=selected(PROTO,"protoman");c.shield=option_is(PROTO,"protoman","mode","protoman","protoman");
        c.damage=1+c.shield;c.recoil=1;c.shots=3-c.shield;
    }
    if(!(s_cli&1)) {
        c.coop=selected(COOP,"coop");
        c.independent=!option_is(COOP,"coop","coop-view","shared","shared");
        /* Only the two online characters are part of the session: two hosts
         * that differ in their unused player three offer the same roster. */
        c.roster=mm2_coop_pack_roster(2,character("player-one",MM2_CHAR_MEGAMAN),character("player-two",MM2_CHAR_PROTOMAN),MM2_CHAR_BASS);
        c.wait_both=option_is(COOP,"coop","wait-both","true","false");
        c.separate_etanks=option_is(COOP,"coop","separate-etanks","true","true");
        /* Online play seats two players: only player two can be a learner. */
        c.learner=selected("mega-man-2-usa.coop.learner","learner") &&
            !option_is("mega-man-2-usa.coop.learner","learner","players","p3","p2");
        if(c.learner)c.wait_both=0;
    }
    /* Online co-op seats exactly two players; a third local seat stays offline. */
    c.roster%=27;
    if(!(s_cli&4)){c.slide=selected("mega-man-2-usa.backport.mm4","slide");c.charge=selected("mega-man-2-usa.backport.mm4","charge");}
    if(!(s_cli&8))c.weapons=selected("mega-man-2-usa.enhancement.weapons","weapons");
    if(!(s_cli&16)) {
        c.wide=selected(CYC_WIDESCREEN_PACKAGE,"widescreen");
        c.spawns=option_is(CYC_WIDESCREEN_PACKAGE,"widescreen","spawns","classic","widened")?MM2_SPAWN_CLASSIC:MM2_SPAWN_WIDENED;
        c.hud=!option_is(CYC_WIDESCREEN_PACKAGE,"widescreen","hud","center","edges");
        c.flicker=selected("mega-man-2-usa.enhancement.noflicker","noflicker");
    }
    if(!(s_cli&32))c.lines=selected("mega-man-2-usa.enhancement.slowdown","slowdown")?262:0;
    return c;
}
static int sources(Settings c) {
    char why[160];uint8_t hash[32];
    if((c.slide||c.charge)&&!g_mm4.prg) {
        const char *donor=nes_mod_netplay_external_rom_path("mega-man-2-usa.backport.mm4",c.slide?"slide":"charge","mm4-usa");
        if(!mm4_donor_load(donor,why,sizeof why)) {
            fprintf(stderr,"[netplay] Mega Man 4 source: %s\n",why);return 0;
        }
    }
    if(c.proto&&!mm2_proto_source_hash(hash)) {
        if(!mm2_proto_load(NULL,why,sizeof why)){fprintf(stderr,"[netplay] Proto Man source: %s\n",why);return 0;}
    }
    return 1;
}
static int describe(Settings c,char *out,int cap) {
    return snprintf(out,cap,"5:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d",c.coop,c.independent,c.roster,c.proto,c.shield,c.damage,c.recoil,c.shots,
        c.slide,c.charge,c.weapons,c.wide,c.spawns,c.flicker,c.hud,c.lines,c.wait_both,c.separate_etanks,c.learner);
}
static int settings_get(char *out,int cap){return describe(current(),out,cap);}
static int settings_offer(char *out,int cap){s_offer=offer();return describe(s_offer,out,cap);}
static void apply(Settings c) {
    s_applying=1;
    mm2_proto_set(c.proto,c.shield);
    mm2_bp_set_feature(0,c.slide);mm2_bp_set_feature(1,c.charge);mm2_weapons_set(c.weapons);
    char aspect[32];const char *local_aspect=NULL;
    if(cyc_session_mods_enabled() && !(s_cli&16) && nes_mod_option_value(CYC_WIDESCREEN_PACKAGE,"widescreen","aspect",aspect,sizeof aspect))local_aspect=aspect;
    mm2_ws_set_mod_enabled(c.wide);mm2_ws_configure(local_aspect,c.spawns==MM2_SPAWN_CLASSIC?"classic":"widened",c.hud?"edges":"center");
    mm2_noflicker_set(c.flicker);mm2_slowdown_set((unsigned)c.lines);
    int view=mm2_coop_view_mode();
    if(cyc_session_mods_enabled() && !(s_cli&1)) {
        char v[16];if(nes_mod_option_value(COOP,"coop","coop-view",v,sizeof v))
            view=!strcmp(v,"split")?1:!strcmp(v,"p1")?2:!strcmp(v,"p2")?3:!strcmp(v,"p3")?4:0;
    }
    if(view==4 && c.roster<27)view=0; /* no player three here: show this peer's own seat */
    if(c.independent&&!view)view=nes_netplay_local_slot()==1?3:2;
    if(!c.independent)view=0;
    mm2_coop_configure(c.coop,c.independent,c.roster,view,c.wait_both,c.separate_etanks);
    mm2_coop_set_learner(c.learner?2u:0u,mm2_coop_learner_health());
    s_applying=0;
}
static int settings_apply(const char *value) {
    Settings c;int version=0,n=0;
    if(s_cli&64){fprintf(stderr,"[netplay] scheduled QA mutations require local play\n");return 0;}
    if(sscanf(value,"%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d%n",&version,&c.coop,&c.independent,&c.roster,&c.proto,&c.shield,&c.damage,&c.recoil,&c.shots,
        &c.slide,&c.charge,&c.weapons,&c.wide,&c.spawns,&c.flicker,&c.hud,&c.lines,&c.wait_both,&c.separate_etanks,&c.learner,&n)!=20||value[n]||version!=5)return 0;
    if(c.learner<0||c.learner>1||(c.learner && (!c.coop || c.wait_both))||c.coop<0||c.coop>1||c.independent<0||c.independent>1||c.roster<0||c.roster>=27||c.proto<0||c.proto>1||c.shield<0||c.shield>1||
       c.wait_both<0||c.wait_both>1||c.separate_etanks<0||c.separate_etanks>1||c.damage!=1+c.shield||c.recoil!=1||c.shots!=3-c.shield||c.slide<0||c.slide>1||c.charge<0||c.charge>1||c.weapons<0||c.weapons>1||
       c.wide<0||c.wide>1||(c.spawns!=MM2_SPAWN_CLASSIC&&c.spawns!=MM2_SPAWN_WIDENED)||c.flicker<0||c.flicker>1||c.hud<0||c.hud>1||c.lines<0||c.lines>262||
       (c.coop&&!c.proto)||(c.independent&&c.coop&&s_width!=256)||!sources(c))return 0;
    /* Co-op is what makes the game two-player: the engine's seat point seats
     * both players and picks this peer's binding row (nes_netplay_seat.h). */
    if(!c.coop||!nes_netplay_seat_point_enter(COOP,"coop",2))return 0;
    if(!s_saved){s_offline=current();s_offline_learners=(unsigned)mm2_coop_learners();s_offline_health=mm2_coop_learner_health();mm2_proto_solo_choice(&s_offline_start,&s_offline_set);s_saved=1;}
    mm2_proto_start_as(MM2_CHAR_PROTOMAN);mm2_proto_set_characters(MM2_SET_MEGA_PROTO);
    apply(c);s_sealed=1;
    if(cyc_extra_scanlines()!=(unsigned)c.lines)return 0;
    return 1;
}
static void settings_restore(void) {
    s_sealed=0;if(s_saved){apply(s_offline);mm2_coop_set_learner(s_offline_learners,s_offline_health);mm2_proto_start_as(s_offline_start);mm2_proto_set_characters(s_offline_set);s_saved=0;}
    nes_netplay_seat_point_leave();s_cli=0;
}
static int timing_get(char *out,int cap){return snprintf(out,cap,"%d:%u",(int)cyc_region(),cyc_extra_scanlines());}
static int timing_offer(char *out,int cap){Settings c=offer();return snprintf(out,cap,"%d:%d",(int)cyc_region(),c.lines);}
static int timing_apply(const char *v){int region;unsigned lines;char tail;if(sscanf(v,"%d:%u%c",&region,&lines,&tail)!=2||region!=(int)cyc_region()||lines>262)return 0;return cyc_set_extra_scanlines(lines);}
static int width_get(char *out,int cap){return snprintf(out,cap,"%d",s_sealed?s_width:(mm2_coop_independent()?256:cyc_video_width()));}
static int width_offer(char *out,int cap) {
    Settings c=offer();int w=256;
    if(c.coop&&c.independent)w=256;
    else if(c.wide){w=cyc_video_width();if(w<=256)w=426;}
    return snprintf(out,cap,"%d",w);
}
static int width_apply(const char *v) {
    char *end;long w=strtol(v,&end,10);if(end==v||*end||w<256||w>CYC_VIDEO_MAX_WIDTH||(w&1))return 0;s_width=(int)w;return 1;
}
/* The Proto Man sheet and the Mega Man 4 donor need no keys of their own: the
 * engine's "mods" key covers the packages' content, and a donor image is
 * accepted only when it matches the manifest's normalized SHA-1. */
NES_MOD_CONSTRUCTOR(register_mm2_net_profile) {
    nes_runner_register_session_keys();
    nes_netplay_session_register("timing",timing_get,timing_apply,NULL);nes_netplay_session_set_offer("timing",timing_offer);
    nes_netplay_session_register("vw",width_get,width_apply,NULL);nes_netplay_session_set_offer("vw",width_offer);
    nes_netplay_session_register("mm2",settings_get,settings_apply,settings_restore);nes_netplay_session_set_offer("mm2",settings_offer);
}
#endif
