#include "hud.h"
#include "checks.h"
#include "wwhd_guest.h"

/*
 * The on-screen panel: a heading with the totals, then one region at a time with the checks the player can do
 * there. "+" marks a check the save's items prove reachable, "?" a check that is reachable only if items the save
 * cannot show (charts, trading-quest items, used small keys) are held. The panel moves to the next region (or the
 * next page of a long region) every few seconds; a tap or click on it moves on at once and pauses the cycling.
 */

#define MAX_ROWS 14
#define LINE_CHARS 64
#define NAME_CHARS 42
#define PANEL_X 16.0f
#define PANEL_Y 128.0f
#define PANEL_W 440.0f
#define TEXT_SIZE 20.0f
#define LINE_H 25.0f
#define PAUSE_SECONDS 20.0f

/* Lines: heading, region, rows, footer. */
static char lines[MAX_ROWS + 3][LINE_CHARS];
static unsigned int line_color[MAX_ROWS + 3];
static unsigned int line_count;

static wwhd_hud_element element;

static unsigned int current_region;
static unsigned int current_page;
static float timer;
static float pause_left;
static int advance_requested;

/* Option values, read again when their revision changes. */
static unsigned long long opt_rev[4];
static int opt_show;
static int opt_possible;
static int opt_rows;
static int opt_seconds;

static float claimed_left = 1e9f, claimed_height;
static int claim_active;

static void append_text_to_line(char* dst, unsigned int* len, const char* text) {
    while (*text && *len + 1 < LINE_CHARS) {
        dst[(*len)++] = *text++;
    }
    dst[*len] = '\0';
}

static void append_number_to_line(char* dst, unsigned int* len, unsigned int value) {
    char digits[10];
    unsigned int n = 0;

    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && n < sizeof digits);

    while (n && *len + 1 < LINE_CHARS) {
        dst[(*len)++] = digits[--n];
    }
    dst[*len] = '\0';
}

static void add_summary_line(unsigned int color, const char* a, unsigned int n1, const char* b, unsigned int n2,
                     const char* c, unsigned int n3, const char* d) {
    char* dst;
    unsigned int len = 0;

    if (line_count >= MAX_ROWS + 3) {
        return;
    }
    dst = lines[line_count];
    dst[0] = '\0';
    append_text_to_line(dst, &len, a);
    if (n1 != 0xFFFFFFFFu) append_number_to_line(dst, &len, n1);
    append_text_to_line(dst, &len, b);
    if (n2 != 0xFFFFFFFFu) append_number_to_line(dst, &len, n2);
    append_text_to_line(dst, &len, c);
    if (n3 != 0xFFFFFFFFu) append_number_to_line(dst, &len, n3);
    append_text_to_line(dst, &len, d);
    line_color[line_count++] = color;
}
#define NONE 0xFFFFFFFFu

/* A check's name without its region prefix ("Windfall Island - "), cut to fit the panel. */
static void add_check_line(unsigned int l, unsigned int region, int sure) {
    const char* name = logic_location_name(l);
    const char* reg = logic_region_name(region);
    char* dst;
    unsigned int len = 0, i = 0;

    if (line_count >= MAX_ROWS + 3) {
        return;
    }

    while (reg[i] && name[i] == reg[i]) {
        i++;
    }
    if (reg[i] == '\0' && name[i] == ' ' && name[i + 1] == '-' && name[i + 2] == ' ') {
        name += i + 3;
    }

    dst = lines[line_count];
    dst[0] = '\0';
    append_text_to_line(dst, &len, sure ? "+ " : "? ");
    for (i = 0; name[i] && i < NAME_CHARS; i++) {
        dst[len++] = name[i];
    }
    if (name[i]) {
        dst[len++] = '.';
        dst[len++] = '.';
    }
    dst[len] = '\0';
    line_color[line_count++] = sure ? 0x80FF80FFu : 0xFFC060FFu;
}

static void read_hud_options(void) {
    unsigned long long r;

    r = wwhd_config_changed("hud");
    if (r != opt_rev[0]) { opt_rev[0] = r; opt_show = wwhd_config_bool("hud", 1); }
    r = wwhd_config_changed("possible");
    if (r != opt_rev[1]) { opt_rev[1] = r; opt_possible = wwhd_config_bool("possible", 1); }
    r = wwhd_config_changed("rows");
    if (r != opt_rev[2]) {
        opt_rev[2] = r;
        opt_rows = wwhd_config_int("rows", 8);
        if (opt_rows < 3) opt_rows = 3;
        if (opt_rows > MAX_ROWS) opt_rows = MAX_ROWS;
    }
    r = wwhd_config_changed("seconds");
    if (r != opt_rev[3]) {
        opt_rev[3] = r;
        opt_seconds = wwhd_config_int("seconds", 6);
        if (opt_seconds < 2) opt_seconds = 2;
    }
}

static unsigned int count_visible_in_region(unsigned int r) {
    return checks_region_available(r) + (opt_possible ? checks_region_possible(r) : 0);
}

/* The region after `r` that has something to show, wrapping around; LG_REGIONS when none has. */
static unsigned int next_visible_region(unsigned int r) {
    unsigned int i;

    for (i = 1; i <= LG_REGIONS; i++) {
        unsigned int c = (r + i) % LG_REGIONS;
        if (count_visible_in_region(c)) {
            return c;
        }
    }
    return LG_REGIONS;
}

static void build_panel_lines(float dt) {
    unsigned int l, shown = 0, skipped = 0, n, pages, skip;

    line_count = 0;

    add_summary_line(0xFFFFFFFFu, "Checks: ", checks_available(), " available, ", checks_possible(), " possible / ",
             checks_total(), "");

    if (count_visible_in_region(current_region) == 0) {
        current_region = next_visible_region(current_region);
        current_page = 0;
        timer = 0.0f;
    }
    if (current_region >= LG_REGIONS) {
        current_region = 0;
        add_summary_line(0xC0C0C0FFu, "Nothing reachable yet", NONE, "", NONE, "", NONE, "");
        return;
    }

    /* Advance on the timer or on a tap. */
    n = count_visible_in_region(current_region);
    pages = (n + (unsigned int)opt_rows - 1) / (unsigned int)opt_rows;

    if (pause_left > 0.0f) {
        pause_left -= dt;
    } else {
        timer += dt;
    }
    if (advance_requested || timer >= (float)opt_seconds) {
        timer = 0.0f;
        if (advance_requested) {
            pause_left = PAUSE_SECONDS;
            current_page = pages;  /* skip the rest of this region */
        } else {
            current_page++;
        }
        advance_requested = 0;
        if (current_page >= pages) {
            current_region = next_visible_region(current_region);
            current_page = 0;
            if (current_region >= LG_REGIONS) {
                current_region = 0;
                return;
            }
            n = count_visible_in_region(current_region);
            pages = (n + (unsigned int)opt_rows - 1) / (unsigned int)opt_rows;
        }
    }

    add_summary_line(0xFFD060FFu, logic_region_name(current_region), NONE, "  ", checks_region_available(current_region),
             " / ", checks_region_total(current_region), "");
    if (pages > 1) {
        char* dst = lines[line_count - 1];
        unsigned int len = 0;
        while (dst[len]) len++;
        append_text_to_line(dst, &len, "  (");
        append_number_to_line(dst, &len, current_page + 1);
        append_text_to_line(dst, &len, "/");
        append_number_to_line(dst, &len, pages);
        append_text_to_line(dst, &len, ")");
    }

    skip = current_page * (unsigned int)opt_rows;
    for (l = 0; l < LG_LOCS && shown < (unsigned int)opt_rows; l++) {
        if (lg_loc_region[l] != current_region || checks_state(l) != CHECK_AVAILABLE) continue;
        if (skipped++ < skip) continue;
        add_check_line(l, current_region, 1);
        shown++;
    }
    if (opt_possible) {
        for (l = 0; l < LG_LOCS && shown < (unsigned int)opt_rows; l++) {
            if (lg_loc_region[l] != current_region || checks_state(l) != CHECK_POSSIBLE) continue;
            if (skipped++ < skip) continue;
            add_check_line(l, current_region, 0);
            shown++;
        }
    }
}

static void claim_touch_input(int visible) {
    float aspect = 0.0f;
    double wide = 0.0;
    float left, height;

    if (!visible) {
        if (claim_active) {
            wwhd_touch_claim(0, 0, 0, 0, 0);
            claim_active = 0;
        }
        return;
    }

    /* Layout units are 1280 x 720 around the centre; a wider picture extends x. */
    if (wwhd_setting_get("display.aspect", WWHD_SETTING_F64, &wide, 8) == 8 && wide >= 1.0) {
        aspect = (float)wide;
    } else {
        aspect = 16.0f / 9.0f;
    }
    left = -360.0f * aspect + PANEL_X;
    height = LINE_H * (float)(line_count) + 12.0f;

    if (!claim_active || left != claimed_left || height != claimed_height) {
        float top = 360.0f - PANEL_Y;
        wwhd_touch_claim(0, left, top - height, left + PANEL_W, top);
        claimed_left = left;
        claimed_height = height;
        claim_active = 1;
    }
}

static void on_touch_event(const wwhd_touch_event* e) {
    if (e->kind == WWHD_TOUCH_UP) {
        advance_requested = 1;
    }
}

static void draw_panel(u32 list) {
    unsigned int i;
    float dt = (float)wwhd_logic_dt();

    read_hud_options();

    if (!opt_show || !checks_loaded()) {
        claim_touch_input(0);
        return;
    }

    build_panel_lines(dt);
    claim_touch_input(1);

    element = (wwhd_hud_element){
        .kind = WWHD_HUD_RECT, .anchor = WWHD_HUD_TOP_LEFT,
        .x = PANEL_X, .y = PANEL_Y, .w = PANEL_W, .h = LINE_H * (float)line_count + 12.0f,
        .thickness = 1, .u1 = 1, .v1 = 1, .rgba = 0x000000B4u
    };
    wwhd_hud_emit(list, &element);

    for (i = 0; i < line_count; i++) {
        unsigned int len = 0;

        while (lines[i][len]) {
            len++;
        }
        element = (wwhd_hud_element){
            .kind = WWHD_HUD_TEXT, .anchor = WWHD_HUD_TOP_LEFT,
            .x = PANEL_X + 10.0f, .y = PANEL_Y + 8.0f + LINE_H * (float)i,
            .size = TEXT_SIZE, .thickness = 1, .u1 = 1, .v1 = 1,
            .rgba = line_color[i], .text = lines[i], .text_bytes = len
        };
        wwhd_hud_emit(list, &element);
    }
}

void hud_register(void) {
    static int touch_registered;

    if (!touch_registered) {
        touch_registered = wwhd_touch_register(on_touch_event);
    }
    wwhd_hud_register(draw_panel, WWHD_HUD_TV);
}
