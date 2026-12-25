#include "mm2_coop.h"
#include "mod_runtime.h"
#include <stdio.h>
#include <string.h>

static const char PACKAGE[] = "mega-man-2-usa.coop";
static void reset_learner(void) {mm2_coop_set_learner(0,0);}
static void activate_learner(void) {
    char health[16]="false",players[16]="p2";
    nes_mod_option_value("mega-man-2-usa.coop.learner","learner","health",health,sizeof health);
    nes_mod_option_value("mega-man-2-usa.coop.learner","learner","players",players,sizeof players);
    unsigned seats=!strcmp(players,"p3")?4u:!strcmp(players,"both")?6u:2u;
    mm2_coop_set_learner(seats,!strcmp(health,"true"));
}
static int character(const char *key,const char *fallback) {
    char value[16];snprintf(value,sizeof value,"%s",fallback);
    nes_mod_option_value(PACKAGE,"coop",key,value,sizeof value);
    int c=mm2_character_parse(value);
    return c<0?mm2_character_parse(fallback):c;
}
static void activate(void) {
    char view[16]="shared",players[8]="2",wait[16]="false",tanks[16]="true";
    nes_mod_option_value(PACKAGE,"coop","coop-view",view,sizeof view);
    nes_mod_option_value(PACKAGE,"coop","players",players,sizeof players);
    nes_mod_option_value(PACKAGE,"coop","wait-both",wait,sizeof wait);
    nes_mod_option_value(PACKAGE,"coop","separate-etanks",tanks,sizeof tanks);
    int count=!strcmp(players,"3")?3:2;
    char second[16];
    if(!nes_mod_option_value(PACKAGE,"coop","player-two",second,sizeof second))second[0]=0;
    int first=character("player-one","megaman");
    int roster=mm2_coop_pack_roster(count,first,mm2_coop_second_character(second,first),character("player-three","bass"));
    int mode=!strcmp(view,"split")?1:!strcmp(view,"p1")?2:!strcmp(view,"p2")?3:!strcmp(view,"p3")?4:0;
    mm2_coop_configure(1,mode!=0,roster,mode,!strcmp(wait,"true"),!strcmp(tanks,"true"));
}
NES_MOD_CONSTRUCTOR(register_mm2_coop_mod) {
    if(!nes_mod_register_reset_callback(reset_learner))
        fprintf(stderr,"[Mods] Failed to register Learner Mode reset\n");
    if (!nes_mod_register_activation_plugin("mega-man-2-usa.coop",activate))
        fprintf(stderr,"[Mods] Failed to register Co-op\n");
    if (!nes_mod_register_activation_plugin("mega-man-2-usa.coop.learner",activate_learner))
        fprintf(stderr,"[Mods] Failed to register Player 2 Learner Mode\n");
}
