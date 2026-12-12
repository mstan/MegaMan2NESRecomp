/* Mega Man 2's projection on the engine's Widescreen mod (cyc_widescreen.h):
 * the engine owns the package, its Aspect option and the presented width;
 * this hook turns the wide stage view on or off and reads Mega Man 2's own
 * choices (spawns, health bars) from the same feature. */
#include "cyc_widescreen.h"
#include "mod_runtime.h"

#include <stdbool.h>
#include <stddef.h>

void mm2_ws_set_mod_enabled(int enabled);
void mm2_ws_configure(const char *aspect, const char *spawns, const char *hud);
void mm2_ws_register(void);

static void apply(void *ctx, bool on, const char *aspect) {
    (void)ctx;
    if (!on) {
        mm2_ws_set_mod_enabled(0);
        return;
    }
    char spawns[32] = "widened", hud[32] = "edges";
    nes_mod_option_value(CYC_WIDESCREEN_PACKAGE, CYC_WIDESCREEN_FEATURE, "spawns", spawns, sizeof spawns);
    nes_mod_option_value(CYC_WIDESCREEN_PACKAGE, CYC_WIDESCREEN_FEATURE, "hud", hud, sizeof hud);
    mm2_ws_configure(aspect, spawns, hud);
    mm2_ws_set_mod_enabled(1);
}

static const CycWidescreen s_widescreen = { apply, NULL };

NES_MOD_CONSTRUCTOR(register_mm2_widescreen_plugin) {
    mm2_ws_register();
    cyc_widescreen_register(&s_widescreen);
}
