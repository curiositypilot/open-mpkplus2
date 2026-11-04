/* OPEN MPK4: the menu. One screen, tabs TRACKS · ARP · GLOBAL; each entry button opens it at its tab (PROG EDIT:
 * TRACKS, CONFIG: ARP, GLOBAL: GLOBAL) and any entry button closes it. − / + walk the tabs; the encoder scrolls (rows,
 * or a value being edited); push edits / runs a row. The rows themselves (names, values, actions) are app.c's. */
#include "app_int.h"
#include <stdio.h>

static const char *const TAB_NAMES[MENU_TABS] = { "TRACKS", "ARP", "GLOBAL" };
static const uint8_t ROWS_TRACKS[] = { MI_TRK_CH, MI_TRK_OUT, MI_TRK_MUTE, MI_TRK_SOLO, MI_TRK_LEN, MI_TRK_SWING, MI_QUANT,
                                       MI_CLEAR_TRACK, MI_CLEAR_PATTERN, MI_SONG };
static const uint8_t ROWS_ARP[] = { MI_ARP_GATE, MI_ARP_ACCENT, MI_ARP_RATCHET, MI_REPEAT };
static const uint8_t ROWS_GLOBAL[] = { MI_THEME, MI_KEYMAP, MI_FLAVOUR, MI_PAD_OCT, MI_CLOCK, MI_CLOCK_OUT, MI_CLICK_CH,
                                       MI_BEND_RANGE, MI_GLIDE_DEPTH, MI_HWTEST };
static const struct { const uint8_t *row; uint8_t n; } TAB[MENU_TABS] = {
    [TAB_TRACKS] = { ROWS_TRACKS, sizeof ROWS_TRACKS },
    [TAB_ARP] = { ROWS_ARP, sizeof ROWS_ARP },
    [TAB_GLOBAL] = { ROWS_GLOBAL, sizeof ROWS_GLOBAL },
};
_Static_assert(MENU_TABS == UI_MENU_TABS, "the screen shows every tab");
_Static_assert(sizeof ROWS_TRACKS + sizeof ROWS_ARP + sizeof ROWS_GLOBAL == MI_COUNT, "every menu row is in one tab");

static uint8_t tab, sel[MENU_TABS];
static bool edit;

void menu_open(int t, int row)
{
    if (A.menu) { A.menu = false; return; }           /* any entry button closes it */
    A.menu = true; edit = false; tab = (uint8_t)t;
    for (int i = 0; i < TAB[t].n; i++) if (TAB[t].row[i] == row) sel[t] = (uint8_t)i;
}
void menu_close(void) { A.menu = false; }

void menu_step(int d)                                 /* − / +: the tabs, round */
{
    tab = (uint8_t)(((tab + d) % MENU_TABS + MENU_TABS) % MENU_TABS);
    edit = false;
}

void menu_encoder(int d)
{
    if (edit) { menu_adjust(TAB[tab].row[sel[tab]], d); return; }
    int s = sel[tab] + d;
    sel[tab] = (uint8_t)(s < 0 ? 0 : s >= TAB[tab].n ? TAB[tab].n - 1 : s);
}

void menu_push(void)
{
    if (!menu_action(TAB[tab].row[sel[tab]])) edit = !edit;
}

void menu_model(ui_model_t *m)
{
    for (int i = 0; i < MENU_TABS; i++) snprintf(m->menu.tabs[i], sizeof m->menu.tabs[i], "%s", TAB_NAMES[i]);
    m->menu.tab = tab; m->menu.edit = edit;
    int cnt = TAB[tab].n, top = sel[tab] - UI_MENU_ROWS / 2;
    top = top > cnt - UI_MENU_ROWS ? cnt - UI_MENU_ROWS : top; top = top < 0 ? 0 : top;
    m->menu.count = (uint8_t)cnt; m->menu.sel = sel[tab]; m->menu.top = (uint8_t)top;
    for (int r = 0; r < UI_MENU_ROWS; r++)
        if (top + r < cnt) menu_row(TAB[tab].row[top + r], m->menu.name[r], sizeof m->menu.name[r], m->menu.value[r], sizeof m->menu.value[r]);
        else m->menu.name[r][0] = m->menu.value[r][0] = 0;
}
