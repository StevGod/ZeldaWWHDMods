/* Native test for src/checks.c and src/hud.c with the host services stubbed and a pretend save.
 * Prints what the panel would show for a few item sets and steps. */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "wwhd_guest.h"
#include "../src/logic.c"

static short fake_sure[LG_ITEMS], fake_most[LG_ITEMS];
static int fake_loaded;

bool read_items_from_save(short* sure, short* most) {
    if (!fake_loaded) return false;
    memcpy(sure, fake_sure, sizeof fake_sure);
    memcpy(most, fake_most, sizeof fake_most);
    return true;
}
static const char* opt_scope = "Standard seed";
static int opt_possible_v = 1, opt_rows_v = 8;
void wwhd_log(const char* m) { (void)m; }
void wwhd_log_int(const char* l, int v) { printf("[log] %s = %d\n", l, v); }
unsigned long long wwhd_config_changed(const char* id) { (void)id; return 1; }
int wwhd_config_bool(const char* id, int f) { return !strcmp(id, "possible") ? opt_possible_v : f; }
int wwhd_config_int(const char* id, int f) { return !strcmp(id, "rows") ? opt_rows_v : f; }
u32 wwhd_config_string(const char* id, char* b, u32 c) { if (strcmp(id, "scope")) return 0; strncpy(b, opt_scope, c); return 1; }
u32 wwhd_setting_get(const char* k, u32 t, void* b, u32 c) { (void)k; (void)t; (void)b; (void)c; return 0; }
int wwhd_touch_claim(u32 s, f32 a, f32 b, f32 c, f32 d) { printf("[touch] slot %u %.0f %.0f %.0f %.0f\n", s, a, b, c, d); return 1; }
int wwhd_touch_register(wwhd_touch_fn f) { (void)f; return 1; }
static double fake_dt = 1.0;
double wwhd_logic_dt(void) { return fake_dt; }
static void (*the_draw)(u32);
u32 wwhd_hud_register(void (*cb)(u32), u32 s) { the_draw = cb; (void)s; return 1; }
u32 wwhd_hud_emit(u32 list, const wwhd_hud_element* e) {
    (void)list;
    if (e->kind == WWHD_HUD_TEXT) printf("  | %.*s\n", (int)e->text_bytes, e->text);
    else printf("  +-- panel h=%.0f\n", e->h);
    return 1;
}
bool collected_update(void) { return false; }
bool collected_is(unsigned int l) { (void)l; return false; }
unsigned int collected_count(void) { return 0; }
void collected_reset(void) {}
#include "../src/checks.c"
#include "../src/hud.c"

static void set(const char* name, int v) {
    /* look the item up through the generated enum order */
    static const char* names[] = {"Hearts"};
    (void)names; (void)name; (void)v;
}

int main(void) {
    int step;
    /* Fresh save: 3 hearts, nothing else. */
    fake_loaded = 1;
    for (int i = 0; i < LG_ITEMS; i++) { fake_sure[i] = 0; fake_most[i] = i < LG_TRACKED ? 0 : 99; }
    fake_sure[LG_HEARTS] = 3;
    fake_sure[LG_PROGRESSIVE_SWORD] = 1;
    fake_sure[LG_PROGRESSIVE_SHIELD] = 1;
    memcpy(fake_most, fake_sure, LG_TRACKED * sizeof(short));
    for (int i = LG_TRACKED; i < LG_ITEMS; i++) fake_most[i] = 99;
    (void)set;

    checks_update();
    printf("== fresh save: %u available, %u possible of %u\n", checks_available(), checks_possible(), checks_total());
    for (step = 0; step < 3; step++) { hud_register(); the_draw(1); printf("--\n"); }

    /* Sail the Great Sea: Wind Waker, songs, sail, grappling hook, bombs, boomerang, bow. */
    fake_sure[LG_WIND_WAKER] = 1; fake_sure[LG_WINDS_REQUIEM] = 1; fake_sure[LG_PROGRESSIVE_SAIL] = 1;
    fake_sure[LG_GRAPPLING_HOOK] = 1; fake_sure[LG_BOMBS] = 1; fake_sure[LG_BOOMERANG] = 1;
    fake_sure[LG_PROGRESSIVE_BOW] = 1; fake_sure[LG_DELIVERY_BAG] = 1; fake_sure[LG_SONG_OF_PASSING] = 1;
    fake_sure[LG_HEARTS] = 6;
    memcpy(fake_most, fake_sure, LG_TRACKED * sizeof(short));
    checks_update();
    printf("== mid game: %u available, %u possible of %u (revision %u)\n", checks_available(), checks_possible(), checks_total(), checks_revision());
    opt_rows_v = 6; opt_rev[2] = 0;
    for (step = 0; step < 14; step++) { hud_register(); the_draw(1); printf("--\n"); }

    /* Save unloaded: nothing drawn. */
    fake_loaded = 0; checks_update(); hud_register(); the_draw(1);
    printf("== unloaded: loaded=%d\n", checks_loaded());
    return 0;
}
