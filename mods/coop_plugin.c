#include "mm2_coop.h"
#include "mod_runtime.h"
#include <stdio.h>
#include <string.h>

static const char PACKAGE[] = "mega-man-2-usa.coop";
static void reset_learner(void) {mm2_coop_set_learner(0,0);}
static void activate_learner(void) {
    char health[16]="false";
    nes_mod_option_value("mega-man-2-usa.coop.learner","learner","health",health,sizeof health);
    mm2_coop_set_learner(1,!strcmp(health,"true"));
}
static void activate(void) {
    char view[16]="shared",p1[16]="megaman",wait[16]="false",tanks[16]="true";
    nes_mod_option_value(PACKAGE,"coop","coop-view",view,sizeof view);
    nes_mod_option_value(PACKAGE,"coop","player-one",p1,sizeof p1);
    nes_mod_option_value(PACKAGE,"coop","wait-both",wait,sizeof wait);
    nes_mod_option_value(PACKAGE,"coop","separate-etanks",tanks,sizeof tanks);
    int mode=!strcmp(view,"split")?1:!strcmp(view,"p1")?2:!strcmp(view,"p2")?3:0;
    mm2_coop_configure(1,mode!=0,!strcmp(p1,"protoman"),mode,!strcmp(wait,"true"),!strcmp(tanks,"true"));
}
NES_MOD_CONSTRUCTOR(register_mm2_coop_mod) {
    if(!nes_mod_register_reset_callback(reset_learner))
        fprintf(stderr,"[Mods] Failed to register Learner Mode reset\n");
    if (!nes_mod_register_activation_plugin("mega-man-2-usa.coop",activate))
        fprintf(stderr,"[Mods] Failed to register Co-op\n");
    if (!nes_mod_register_activation_plugin("mega-man-2-usa.coop.learner",activate_learner))
        fprintf(stderr,"[Mods] Failed to register Player 2 Learner Mode\n");
}
