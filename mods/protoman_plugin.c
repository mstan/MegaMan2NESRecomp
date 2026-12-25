#include "mm2_proto.h"
#include "mm2_coop.h"
#include "mod_runtime.h"
#include <stdio.h>
#include <string.h>

static const char PACKAGE[] = "mega-man-2-usa.character.protoman";
static void reset(void) { mm2_coop_configure(0,0,MM2_COOP_DEFAULT_ROSTER,0,0,1);mm2_proto_set(0,0);mm2_proto_start_as(MM2_CHAR_PROTOMAN);mm2_proto_set_characters(MM2_SET_MEGA_PROTO); }
static void activate(void) {
    char why[160];
    if (!mm2_proto_load(NULL, why, sizeof why)) {
        fprintf(stderr, "[Mods] Proto Man: %s\n", why); return;
    }
    char start[16]="protoman";
    nes_mod_option_value(PACKAGE,"protoman","start",start,sizeof start);
    int character=mm2_character_parse(start);
    mm2_proto_start_as(character<0?MM2_CHAR_PROTOMAN:character);
    char characters[32]="megaman-protoman";
    nes_mod_option_value(PACKAGE,"protoman","characters",characters,sizeof characters);
    mm2_proto_set_characters(mm2_proto_characters_parse(characters));
    char mode[16]="protoman";
    nes_mod_option_value(PACKAGE,"protoman","mode",mode,sizeof mode);
    mm2_proto_set(1,!strcmp(mode,"protoman"));
}
NES_MOD_CONSTRUCTOR(register_mm2_protoman) {
    mm2_proto_register();
    if (!nes_mod_register_reset_callback(reset) ||
        !nes_mod_register_activation_plugin("mega-man-2-usa.character.protoman", activate))
        fprintf(stderr, "[Mods] Failed to register Proto Man\n");
}
