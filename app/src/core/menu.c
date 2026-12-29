/* Compagnon core: editing on the E16 (menu.h). */
#include "menu.h"

/* The editor's LED_PALETTE (hsvHex: 16 hues at 100 / 75 / 50 / 30 %
 * saturation, then white, greys, off), byte for byte: a colour picked in
 * the editor is found here. editor_codec_test.mjs compares the two. */
const uint8_t e1_palette[E1_PALETTE_N][3] = {
    {255, 0, 0}, {255, 96, 0}, {255, 191, 0}, {223, 255, 0},
    {128, 255, 0}, {32, 255, 0}, {0, 255, 64}, {0, 255, 159},
    {0, 255, 255}, {0, 159, 255}, {0, 64, 255}, {32, 0, 255},
    {128, 0, 255}, {223, 0, 255}, {255, 0, 191}, {255, 0, 96},
    {255, 64, 64}, {255, 135, 64}, {255, 207, 64}, {231, 255, 64},
    {159, 255, 64}, {88, 255, 64}, {64, 255, 112}, {64, 255, 183},
    {64, 255, 255}, {64, 183, 255}, {64, 112, 255}, {88, 64, 255},
    {159, 64, 255}, {231, 64, 255}, {255, 64, 207}, {255, 64, 135},
    {255, 128, 128}, {255, 175, 128}, {255, 223, 128}, {239, 255, 128},
    {191, 255, 128}, {143, 255, 128}, {128, 255, 159}, {128, 255, 207},
    {128, 255, 255}, {128, 207, 255}, {128, 159, 255}, {143, 128, 255},
    {191, 128, 255}, {239, 128, 255}, {255, 128, 223}, {255, 128, 175},
    {255, 179, 179}, {255, 207, 179}, {255, 236, 179}, {245, 255, 179},
    {217, 255, 179}, {188, 255, 179}, {179, 255, 198}, {179, 255, 226},
    {179, 255, 255}, {179, 226, 255}, {179, 198, 255}, {188, 179, 255},
    {217, 179, 255}, {245, 179, 255}, {255, 179, 236}, {255, 179, 207},
    {255, 255, 255}, {160, 160, 160}, {96, 96, 96}, {48, 48, 48},
    {0, 0, 0},
};

enum { I_LABEL, I_COLOUR, I_SPECIAL, I_DEST1, I_DEST2, I_PUSH, I_PCC, I_PCH, I_PPORTS, I_RAMP, I_MODE,
       I_RANDOM, I_SNAP, I_COPY, I_PASTE, I_CLEAR, I_PAGE, I_SCENE,
       I_TYPE, I_CH, I_PORTS, I_CC, I_LSB, I_MIN, I_MAX, I_ANCHOR, I_DISPLAY, I_FROM, I_TO, I_DEC,
       I_UNIT, I_BIPOLAR, I_LABEL2, I_LEARN,
       I_PG_TITLE, I_PG_CH, I_PG_PORTS, I_PG_RND, I_PG_GLIDE, I_PG_RAMP,
       I_SC_TITLE, I_SC_MODE, I_SC_CTLCH, I_SC_TXE, I_SC_TXP, I_SC_TXR, I_SC_BCAST, I_SC_LED,
       I_SC_BG, I_SC_SAVER, I_SC_ASK };

/* Name tables as char arrays, not pointers: a pointer table is relocated
 * data, in RAM. */
static const char item_name[][11] = {
    "Label", "Colour", "Special", "Dest 1", "Dest 2", "Push", "Push CC", "Push ch", "Push port", "Ramp", "Mode",
    "Random", "Snapshot", "Copy", "Paste", "Clear", "Page", "Scene",
    "Type", "Channel", "Ports", "CC", "LSB CC", "Min", "Max", "Anchor", "Display", "From", "To", "Decimals",
    "Unit", "Bipolar", "Label", "Learn",
    "Title", "Channel", "Ports", "Random", "Glide", "Anch ramp",
    "Title", "Mode", "Control ch", "Tx entry", "Tx page", "Tx preset", "Page SysEx", "LED level",
    "Unlit", "Saver", "Status",
};

static const uint8_t lv_knob[] = {I_LABEL, I_COLOUR, I_SPECIAL, I_DEST1, I_DEST2, I_PUSH, I_PCC, I_PCH,
                                  I_PPORTS, I_RAMP, I_MODE, I_RANDOM, I_SNAP, I_COPY, I_PASTE, I_CLEAR, I_PAGE,
                                  I_SCENE};
static const uint8_t lv_dest[] = {I_TYPE, I_CH, I_PORTS, I_CC, I_LSB, I_MIN, I_MAX, I_ANCHOR, I_DISPLAY,
                                  I_FROM, I_TO, I_DEC, I_UNIT, I_BIPOLAR, I_LABEL2, I_LEARN};
static const uint8_t lv_page[] = {I_PG_TITLE, I_PG_CH, I_PG_PORTS, I_PG_RND, I_PG_GLIDE, I_PG_RAMP};
static const uint8_t lv_scene[] = {I_SC_TITLE, I_SC_MODE, I_SC_CTLCH, I_SC_TXE, I_SC_TXP, I_SC_TXR,
                                   I_SC_BCAST, I_SC_LED, I_SC_BG, I_SC_SAVER, I_SC_ASK};

/* Encoder modes in the editor's order; a knob's list starts with Scene and
 * ends with Steps 2-16, the scene's has neither. */
static const uint8_t mode_order[] = {E1_ACC_SCENE, E1_ACC_DIV8, E1_ACC_DIV4, E1_ACC_DIV2, E1_ACC_ACC0,
                                     E1_ACC_ACC1, E1_ACC_ACC2, E1_ACC_ACC3, E1_ACC_LSP2, E1_ACC_LSP4,
                                     E1_ACC_LSP6, E1_ACC_FINE1, E1_ACC_FINE2, E1_ACC_FINE3};
#define MODES_PLAIN ((int)sizeof mode_order)
static const char acc_name[][6] = {"div8", "div4", "div2", "acc0", "acc1", "acc2", "acc3",
                                       "lsp2", "lsp4", "lsp6", "scene", "fine2", "fine1", "fine3"};
static const char ports_name[][7] = {"none", "TRS1", "TRS2", "TRS1+2", "USB", "USB+T1", "USB+T2", "all"};
static const char type_name[][10] = {"off", "CC 7-bit", "CC 14-bit"};
static const char disp_name[][8] = {"0-127", "0-100", "0-1000", "0-9999", "custom", "on/off", "raw", "Live dB"};
static const char push_name[][10] = {"none", "swap", "anchor", "next", "CC mom", "CC toggle"};
static const char special_name[][9] = {"none", "snapshot", "random"};
static const char sat_name[][5] = {"", " 75%", " 50%", " 30%"};
static const char grey_name[][7] = {"white", "grey 1", "grey 2", "grey 3", "off"};
static const char charset[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-_+/#&:!?'%()*=<>~";

static e1_control_t *knob(const e1_menu_t *m) { return &m->s->ctl[m->ctl]; }
static e1_dest_t *dst(const e1_menu_t *m) { return &knob(m)->dest[m->dest & 1]; }
static e1_page_t *pg(const e1_menu_t *m) { return &m->s->page[m->ctl / E1_ENCODERS]; }

static int items(const e1_menu_t *m, const uint8_t **it)
{
    switch (m->level) {
    case E1_MN_DEST: *it = lv_dest; return (int)sizeof lv_dest;
    case E1_MN_PAGE: *it = lv_page; return (int)sizeof lv_page;
    case E1_MN_SCENE: *it = lv_scene; return (int)sizeof lv_scene;
    case E1_MN_KNOB: *it = lv_knob; return (int)sizeof lv_knob;
    default: *it = 0; return 0;
    }
}

static int shown(const e1_menu_t *m, int id)
{
    const e1_control_t *k = knob(m);
    const e1_dest_t *x = dst(m);
    switch (id) {
    case I_DEST1: case I_DEST2: case I_PUSH: case I_MODE: case I_RANDOM: case I_SNAP:
        return k->special == E1_SP_NONE;
    case I_PCC: case I_PCH: case I_PPORTS:
        return k->special == E1_SP_NONE && E1_PUSH_IS_CC(k->push);
    case I_RAMP:
        return k->special == E1_SP_NONE && k->push == E1_PUSH_ANCHOR;
    case I_CH: case I_PORTS: case I_CC: case I_MIN: case I_MAX: case I_ANCHOR: case I_DISPLAY: case I_BIPOLAR:
        return x->type != E1_T_OFF;
    case I_LSB:
        return x->type == E1_T_CC14;
    case I_FROM: case I_TO: case I_DEC: case I_UNIT:
        return x->type != E1_T_OFF && x->display == E1_DISP_CUSTOM;
    case I_LABEL2:
        return m->dest == 1 && x->type != E1_T_OFF;
    default:
        return 1;
    }
}

int e1_menu_rows(const e1_menu_t *m)
{
    const uint8_t *it;
    int n = items(m, &it), r = 0;
    for (int i = 0; i < n; i++)
        r += shown(m, it[i]);
    return r;
}

static int item_at(const e1_menu_t *m, int row)
{
    const uint8_t *it;
    int n = items(m, &it);
    for (int i = 0; i < n; i++)
        if (shown(m, it[i]) && row-- == 0)
            return it[i];
    return -1;
}

/* The cursor on a shown row, and on screen. */
static void fix(e1_menu_t *m)
{
    int rows = e1_menu_rows(m);
    if (m->cur >= rows)
        m->cur = (uint8_t)(rows ? rows - 1 : 0);
    if (m->cur < m->top)
        m->top = m->cur;
    if (m->cur >= m->top + E1_MENU_ROWS)
        m->top = (uint8_t)(m->cur - E1_MENU_ROWS + 1);
    int max_top = rows > E1_MENU_ROWS ? rows - E1_MENU_ROWS : 0;
    if (m->top > max_top)
        m->top = (uint8_t)max_top;
}

static void touched(e1_menu_t *m)
{
    m->changed = 1;
    m->mapped = 1;
}

/* ---- the editor's rules ---- */

static uint16_t middle(const e1_dest_t *x) { return (uint16_t)((x->min + x->max + 1) / 2); }

/* setType(): a range rescaled between 7 and 14 bits; from Off, the full
 * range on CC = the knob's number; 14-bit pairs the LSB on CC + 32. */
static void set_type(e1_dest_t *x, uint8_t v, int e)
{
    uint8_t old = x->type;
    if (v == old)
        return;
    uint32_t from = e1_type_max(old), to = e1_type_max(v);
    if (old && v && from != to) {
        uint16_t *f[3] = {&x->min, &x->max, &x->anchor};
        for (int i = 0; i < 3; i++)
            *f[i] = (uint16_t)((2u * *f[i] * to + from) / (2u * from)); /* Math.round */
    } else if (!old) {
        x->min = 0;
        x->max = (uint16_t)to;
        x->anchor = 0;
        x->display = E1_DISP_127;
        if (!x->number)
            x->number = (uint8_t)(e + 1);
    }
    if (!v) {
        uint16_t *f[3] = {&x->min, &x->max, &x->anchor};
        for (int i = 0; i < 3; i++)
            if (*f[i] > 127)
                *f[i] = 127;
    }
    if (v == E1_T_CC14 && old != E1_T_CC14 && x->number + 32 <= 127)
        x->number2 = (uint8_t)(x->number + 32);
    if ((x->dflags & E1_DF_BIPOLAR) && old != v)
        x->anchor = middle(x);
    x->type = v;
}

/* One special knob of a kind a page; a special one doesn't swap, step or
 * send a push CC. */
static void set_special(e1_menu_t *m, uint8_t v)
{
    e1_control_t *k = knob(m);
    if (v != E1_SP_NONE) {
        int p0 = m->ctl / E1_ENCODERS * E1_ENCODERS;
        for (int e = 0; e < E1_ENCODERS; e++)
            if (p0 + e != m->ctl && m->s->ctl[p0 + e].special == v)
                m->s->ctl[p0 + e].special = E1_SP_NONE;
        if (k->push == E1_PUSH_SWAP || k->push == E1_PUSH_NEXT || E1_PUSH_IS_CC(k->push))
            k->push = E1_PUSH_NONE;
        if (k->accel >= E1_ACC_STEPS)
            k->accel = E1_ACC_SCENE;
    }
    k->special = v;
}

/* A new CC push's CC (the editor's setPush): the page's lowest from 20 up
 * that nothing on the push's channel uses, nor the remote's 102-117. */
static uint8_t free_cc(const e1_menu_t *m)
{
    const e1_scene_t *s = m->s;
    const e1_page_t *g = pg(m);
    const e1_control_t *k = knob(m);
    int p0 = m->ctl / E1_ENCODERS * E1_ENCODERS;
    uint8_t ch = E1_ROUTE_CH(k->push_route) ? E1_ROUTE_CH(k->push_route) : g->channel;
    uint32_t used[4] = {0, 0, 0, 0};
#define MARK(n) (used[((n) & 127) >> 5] |= 1u << ((n) & 31))
    for (int e = 0; e < E1_ENCODERS; e++) {
        const e1_control_t *o = &s->ctl[p0 + e];
        if (o->special)
            continue;
        for (int d = 0; d < E1_DESTS; d++) {
            const e1_dest_t *x = &o->dest[d];
            if (x->type && (x->channel ? x->channel : g->channel) == ch) {
                MARK(x->number);
                if (x->type == E1_T_CC14)
                    MARK(x->number2);
            }
        }
        uint8_t och = E1_ROUTE_CH(o->push_route) ? E1_ROUTE_CH(o->push_route) : g->channel;
        if (o != k && E1_PUSH_IS_CC(o->push) && och == ch)
            MARK(o->push_cc);
    }
#undef MARK
    unsigned cc = 20;
    while (cc < 127 && ((used[cc >> 5] >> (cc & 31) & 1u) || (s->pc_channel == ch && cc >= 102 && cc <= 117)))
        cc++;
    return (uint8_t)cc;
}

static int palette_of(const uint8_t *rgb)
{
    for (int i = 0; i < E1_PALETTE_N; i++)
        if (e1_palette[i][0] == rgb[0] && e1_palette[i][1] == rgb[1] && e1_palette[i][2] == rgb[2])
            return i;
    return -1;
}

static int mode_index(uint8_t a)
{
    if (a >= E1_ACC_STEPS)
        return MODES_PLAIN + (a - E1_ACC_STEPS);
    for (int i = 0; i < MODES_PLAIN; i++)
        if (mode_order[i] == a)
            return i;
    return 0;
}

static uint8_t mode_at(int i)
{
    return i < MODES_PLAIN ? mode_order[i] : (uint8_t)(E1_ACC_STEPS + i - MODES_PLAIN);
}

/* ---- values ---- */

static void range(const e1_menu_t *m, int id, int *lo, int *hi)
{
    const e1_dest_t *x = dst(m);
    *lo = 0;
    switch (id) {
    case I_COLOUR: *hi = E1_PALETTE_N - 1; break;
    case I_SPECIAL: *hi = E1_SP_COUNT - 1; break;
    case I_PUSH: *hi = E1_PUSH_COUNT - 1; break;
    case I_PCC: case I_CC: case I_LSB: *hi = 127; break;
    case I_PCH: case I_CH: case I_SC_CTLCH: *hi = 16; break;
    case I_PPORTS: case I_PORTS: case I_PG_PORTS: case I_SC_BCAST: *hi = E1_PORT_ALL; break;
    case I_MODE: *hi = MODES_PLAIN + E1_STEPS_MAX - 2; break;
    case I_RANDOM: case I_SNAP: case I_BIPOLAR: case I_SC_TXE: case I_SC_TXP: case I_SC_TXR: case I_SC_ASK:
        *hi = 1;
        break;
    case I_TYPE: *hi = E1_T_COUNT - 1; break;
    case I_MIN: case I_MAX: case I_ANCHOR: *hi = e1_type_max(x->type); break;
    case I_DISPLAY: *hi = E1_DISP_COUNT - 1; break;
    case I_FROM: case I_TO: *lo = -32768; *hi = 32767; break;
    case I_DEC: *hi = 3; break;
    case I_PG_CH: *lo = 1; *hi = 16; break;
    case I_PG_RND: *lo = 1; *hi = E1_RND_AMT_MAX; break;
    case I_PG_GLIDE: *hi = E1_RND_GLIDE_MAX; break;
    case I_PG_RAMP: *hi = E1_RAMP_MAX; break;
    case I_RAMP: *hi = E1_RAMP_MAX + 1; break; /* 0 = the page's */
    case I_SC_MODE: *lo = 1; *hi = MODES_PLAIN - 1; break;
    case I_SC_LED: *lo = 1; *hi = 100; break;
    case I_SC_BG: *hi = 100; break;
    case I_SC_SAVER: *hi = E1_SSAVER_MAX; break;
    default: *hi = 0; break; /* not a value */
    }
}

static int get(const e1_menu_t *m, int id)
{
    const e1_scene_t *s = m->s;
    const e1_control_t *k = knob(m);
    const e1_dest_t *x = dst(m);
    const e1_page_t *g = pg(m);
    switch (id) {
    case I_COLOUR: return palette_of(k->rgb);
    case I_SPECIAL: return k->special;
    case I_PUSH: return k->push;
    case I_PCC: return k->push_cc;
    case I_PCH: return E1_ROUTE_CH(k->push_route);
    case I_PPORTS: return E1_ROUTE_PORTS(k->push_route);
    case I_RAMP: return k->dest[0].ramp;
    case I_MODE: return mode_index(k->accel);
    case I_RANDOM: return !(k->flags & E1_CF_NO_RANDOM);
    case I_SNAP: return !(k->flags & E1_CF_NO_SNAP);
    case I_TYPE: return x->type;
    case I_CH: return x->channel;
    case I_PORTS: return x->ports;
    case I_CC: return x->number;
    case I_LSB: return x->number2;
    case I_MIN: return x->min;
    case I_MAX: return x->max;
    case I_ANCHOR: return x->anchor;
    case I_DISPLAY: return x->display;
    case I_FROM: return x->disp_lo;
    case I_TO: return x->disp_hi;
    case I_DEC: return x->disp_dec;
    case I_BIPOLAR: return (x->dflags & E1_DF_BIPOLAR) != 0;
    case I_PG_CH: return g->channel;
    case I_PG_PORTS: return g->ports;
    case I_PG_RND: return g->rnd_amt;
    case I_PG_GLIDE: return g->rnd_glide;
    case I_PG_RAMP: return g->anc_ramp;
    case I_SC_MODE: return mode_index(s->accel);
    case I_SC_CTLCH: return s->pc_channel;
    case I_SC_TXE: return s->tx_entry;
    case I_SC_TXP: return s->tx_page;
    case I_SC_TXR: return s->tx_preset;
    case I_SC_BCAST: return s->bcast_ports;
    case I_SC_LED: return s->led_level;
    case I_SC_BG: return s->bg_level;
    case I_SC_SAVER: return s->ssaver;
    case I_SC_ASK: return s->state_ask;
    default: return 0;
    }
}

static void set_flag(uint8_t *f, uint8_t bit, int clear)
{
    *f = (uint8_t)(clear ? *f & ~bit : *f | bit);
}

static void set(e1_menu_t *m, int id, int v)
{
    e1_scene_t *s = m->s;
    e1_control_t *k = knob(m);
    e1_dest_t *x = dst(m);
    e1_page_t *g = pg(m);
    uint8_t b = (uint8_t)v;
    switch (id) {
    case I_COLOUR:
        for (int i = 0; i < 3; i++)
            k->rgb[i] = e1_palette[v][i];
        break;
    case I_SPECIAL: set_special(m, b); break;
    case I_PUSH:
        if (E1_PUSH_IS_CC(b) && !E1_PUSH_IS_CC(k->push))
            k->push_cc = free_cc(m);
        k->push = b;
        break;
    case I_PCC: k->push_cc = b; break;
    case I_PCH: k->push_route = E1_ROUTE(b, E1_ROUTE_PORTS(k->push_route)); break;
    case I_PPORTS: k->push_route = E1_ROUTE(E1_ROUTE_CH(k->push_route), b); break;
    case I_RAMP: k->dest[0].ramp = b; break;
    case I_MODE: k->accel = mode_at(v); break;
    case I_RANDOM: set_flag(&k->flags, E1_CF_NO_RANDOM, v); break;
    case I_SNAP: set_flag(&k->flags, E1_CF_NO_SNAP, v); break;
    case I_TYPE: set_type(x, b, m->ctl % E1_ENCODERS); break;
    case I_CH: x->channel = b; break;
    case I_PORTS: x->ports = b; break;
    case I_CC: {
        int paired = x->type == E1_T_CC14 && x->number2 == x->number + 32; /* a standard pair stays one */
        x->number = b;
        if (paired && b + 32 <= 127)
            x->number2 = (uint8_t)(b + 32);
        break;
    }
    case I_LSB: x->number2 = b; break;
    case I_MIN: x->min = (uint16_t)v; break;
    case I_MAX: x->max = (uint16_t)v; break;
    case I_ANCHOR: x->anchor = (uint16_t)v; break;
    case I_DISPLAY: x->display = b; break;
    case I_FROM: x->disp_lo = (int16_t)v; break;
    case I_TO: x->disp_hi = (int16_t)v; break;
    case I_DEC: x->disp_dec = b; break;
    case I_BIPOLAR:
        set_flag(&x->dflags, E1_DF_BIPOLAR, !v);
        if (v)
            x->anchor = middle(x);
        break;
    case I_PG_CH: g->channel = b; break;
    case I_PG_PORTS: g->ports = b; break;
    case I_PG_RND: g->rnd_amt = b; break;
    case I_PG_GLIDE: g->rnd_glide = b; break;
    case I_PG_RAMP: g->anc_ramp = b; break;
    case I_SC_MODE: s->accel = mode_at(v); break;
    case I_SC_CTLCH: s->pc_channel = b; break;
    case I_SC_TXE: s->tx_entry = b; break;
    case I_SC_TXP: s->tx_page = b; break;
    case I_SC_TXR: s->tx_preset = b; break;
    case I_SC_BCAST: s->bcast_ports = b; break;
    case I_SC_LED: s->led_level = b; break;
    case I_SC_BG: s->bg_level = b; break;
    case I_SC_SAVER: s->ssaver = b; break;
    case I_SC_ASK: s->state_ask = b; break;
    default: return;
    }
    touched(m);
}

/* Min / Max / Anchor of a Live dB dest: shown and turned in dB. */
static int in_db(const e1_menu_t *m, int id)
{
    return (id == I_MIN || id == I_MAX || id == I_ANCHOR) && dst(m)->display == E1_DISP_LIVEDB;
}

/* CC value v, steps x 0.1 dB on (coarse: x 1 dB), at least a CC value each. */
static int32_t db_step(uint8_t type, int v, int steps, int coarse)
{
    int32_t nv = e1_livedb_out(type, e1_livedb(type, (uint16_t)v) + steps * (coarse ? 10 : 1));
    if (steps > 0 ? nv < v + steps : nv > v + steps)
        nv = v + steps;
    return nv;
}

/* Knob 1 (or Shift + knob 1: 1/16 of the range) on a value. A colour that
 * isn't in the palette ("custom") goes to its first or last entry. */
static void change(e1_menu_t *m, int id, int steps, int coarse)
{
    int lo, hi;
    range(m, id, &lo, &hi);
    if (hi <= lo && lo == 0)
        return;
    int v = get(m, id);
    if (v < lo || v > hi)
        v = steps > 0 ? lo - 1 : hi + 1;
    int32_t step = coarse ? (hi - lo + 1) / 16 : 1;
    if (step < 1)
        step = 1;
    int32_t nv = in_db(m, id) ? db_step(dst(m)->type, v, steps, coarse) : v + steps * step;
    nv = nv < lo ? lo : nv > hi ? hi : nv;
    if (nv != get(m, id))
        set(m, id, (int)nv);
}

/* ---- text ---- */

static char *text_buf(const e1_menu_t *m, int f, int *len)
{
    e1_control_t *k = knob(m);
    *len = 0;
    if (f == 1) {
        if (m->text != E1_TX_LABEL && m->text != E1_TX_LABEL2)
            return 0;
        *len = E1_ABBR_LEN;
        return m->text == E1_TX_LABEL ? k->abbr : k->abbr2;
    }
    if (f != 0)
        return 0;
    switch (m->text) {
    case E1_TX_LABEL: *len = E1_LABEL_LEN; return k->label;
    case E1_TX_LABEL2: *len = E1_LABEL_LEN; return k->label2;
    case E1_TX_UNIT: *len = E1_UNIT_LEN; return dst(m)->unit;
    case E1_TX_PAGE: *len = E1_LABEL_LEN; return pg(m)->title;
    case E1_TX_SCENE: *len = E1_LABEL_LEN; return m->s->title;
    default: return 0;
    }
}

const char *e1_menu_text(const e1_menu_t *m, int f, int *len)
{
    if (m->level != E1_MN_TEXT) {
        *len = 0;
        return 0;
    }
    return text_buf(m, f, len);
}

/* NUL-padded: spaces up to the last character, NULs after. */
static void tidy(char *b, int n)
{
    int last = -1;
    for (int i = 0; i < n; i++)
        if (b[i] && b[i] != ' ')
            last = i;
    for (int i = 0; i < n; i++)
        b[i] = i <= last ? (b[i] ? b[i] : ' ') : 0;
}

void e1_menu_text_turn(e1_menu_t *m, int kn, int steps)
{
    if (m->level != E1_MN_TEXT || !steps || kn < 0)
        return;
    int n0, n1 = 0, i = kn;
    char *b = text_buf(m, 0, &n0);
    if (i >= n0) {
        i -= n0;
        b = text_buf(m, 1, &n1);
        if (!b || i >= n1)
            return;
    } else {
        n1 = n0;
    }
    int n = (int)sizeof charset - 1, at = 0;
    char c = b[i] ? b[i] : ' ';
    for (int j = 0; j < n; j++)
        if (charset[j] == c)
            at = j;
    at = ((at + steps) % n + n) % n;
    b[i] = charset[at];
    tidy(b, kn >= n0 ? n1 : n0);
    m->text_pos = (int8_t)kn;
    touched(m);
}

/* ---- navigation ---- */

void e1_menu_open(e1_menu_t *m, e1_scene_t *s, int ctl)
{
    m->s = s;
    m->ctl = ctl < 0 ? 0 : ctl >= E1_CONTROLS ? E1_CONTROLS - 1 : ctl;
    m->level = E1_MN_KNOB;
    m->dest = 0;
    m->cur = m->top = 0;
    m->editing = 0;
    m->learn = 0;
    m->changed = m->mapped = 0;
    m->text_pos = -1;
}

static void go(e1_menu_t *m, uint8_t level)
{
    m->up_cur[m->level == E1_MN_KNOB ? 0 : 1] = m->cur;
    if (level == E1_MN_TEXT)
        m->text_from = m->level;
    m->level = level;
    m->cur = m->top = 0;
    m->text_pos = -1;
}

void e1_menu_turn(e1_menu_t *m, int steps, int coarse)
{
    if (!steps || m->level == E1_MN_TEXT)
        return;
    if (m->editing) {
        change(m, item_at(m, m->cur), steps, coarse);
    } else {
        int c = m->cur + steps, rows = e1_menu_rows(m);
        m->cur = (uint8_t)(c < 0 ? 0 : c >= rows ? rows - 1 : c);
    }
    fix(m);
}

int e1_menu_tap(e1_menu_t *m)
{
    if (m->level == E1_MN_TEXT)
        return E1_MN_NOTHING;
    if (m->editing) {
        m->editing = 0;
        return E1_MN_EDITED;
    }
    e1_control_t *k = knob(m);
    int id = item_at(m, m->cur);
    switch (id) {
    case I_DEST1: case I_DEST2:
        m->dest = id == I_DEST2;
        go(m, E1_MN_DEST);
        return E1_MN_OPENED;
    case I_PAGE: go(m, E1_MN_PAGE); return E1_MN_OPENED;
    case I_SCENE: go(m, E1_MN_SCENE); return E1_MN_OPENED;
    case I_LABEL: m->text = E1_TX_LABEL; go(m, E1_MN_TEXT); return E1_MN_OPENED;
    case I_LABEL2: m->text = E1_TX_LABEL2; go(m, E1_MN_TEXT); return E1_MN_OPENED;
    case I_UNIT: m->text = E1_TX_UNIT; go(m, E1_MN_TEXT); return E1_MN_OPENED;
    case I_PG_TITLE: m->text = E1_TX_PAGE; go(m, E1_MN_TEXT); return E1_MN_OPENED;
    case I_SC_TITLE: m->text = E1_TX_SCENE; go(m, E1_MN_TEXT); return E1_MN_OPENED;
    case I_COPY:
        m->clip = *k;
        m->has_clip = 1;
        return E1_MN_COPIED;
    case I_PASTE: {
        if (!m->has_clip)
            return E1_MN_NO_CLIP;
        uint8_t sp = m->clip.special;
        *k = m->clip;
        k->special = E1_SP_NONE;
        set_special(m, sp); /* still one of a kind a page */
        touched(m);
        fix(m);
        return E1_MN_PASTED;
    }
    case I_CLEAR:
        e1_control_default(k, m->ctl % E1_ENCODERS);
        touched(m);
        fix(m);
        return E1_MN_CLEARED;
    case I_LEARN:
        m->learn = !m->learn;
        return m->learn ? E1_MN_LEARNING : E1_MN_LEARN_OFF;
    case -1:
        return E1_MN_NOTHING;
    default:
        m->editing = 1;
        return E1_MN_EDITING;
    }
}

int e1_menu_back(e1_menu_t *m)
{
    if (m->learn) {
        m->learn = 0;
        return 0;
    }
    if (m->editing) {
        m->editing = 0;
        return 0;
    }
    if (m->level == E1_MN_TEXT) {
        m->level = m->text_from;
        m->cur = m->up_cur[m->level == E1_MN_KNOB ? 0 : 1];
    } else if (m->level != E1_MN_KNOB) {
        m->level = E1_MN_KNOB;
        m->cur = m->up_cur[0];
    } else {
        return 1;
    }
    m->top = 0;
    fix(m);
    return 0;
}

int e1_menu_learn(e1_menu_t *m, const uint8_t *msg, int len)
{
    if (!m->learn || m->level != E1_MN_DEST || len < 3 || (msg[0] & 0xF0u) != 0xB0u)
        return 0;
    e1_dest_t *x = dst(m);
    if (x->type == E1_T_OFF)
        set_type(x, E1_T_CC7, m->ctl % E1_ENCODERS);
    uint8_t ch = (uint8_t)((msg[0] & 15u) + 1u), cc = msg[1] & 127u;
    x->channel = ch == pg(m)->channel ? 0 : ch;
    x->number = cc;
    if (x->type == E1_T_CC14 && cc + 32 <= 127)
        x->number2 = (uint8_t)(cc + 32);
    m->learn = 0;
    touched(m);
    fix(m);
    return 1;
}

/* ---- text for the screen ---- */

static char *put_s(char *p, const char *s, char *end)
{
    while (*s && p < end)
        *p++ = *s++;
    *p = 0;
    return p;
}

/* v with dec decimals: 5, 1 -> "0.5"; -1205, 2 -> "-12.05". */
static char *put_i(char *p, int32_t v, int dec, char *end)
{
    char t[16];
    int n = 0;
    uint32_t a = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
    for (; n < dec; a /= 10)
        t[n++] = (char)('0' + a % 10);
    if (dec)
        t[n++] = '.';
    do {
        t[n++] = (char)('0' + a % 10);
        a /= 10;
    } while (a);
    if (v < 0)
        t[n++] = '-';
    while (n && p < end)
        *p++ = t[--n];
    *p = 0;
    return p;
}

static void label_text(char *out, const char *l, int n, char *end)
{
    char *p = out;
    for (int i = 0; i < n && l[i] && p < end; i++)
        *p++ = l[i];
    *p = 0;
}

static void value(const e1_menu_t *m, int id, char *out)
{
    char *p = out, *end = out + E1_MENU_VALUE - 1;
    const e1_control_t *k = knob(m);
    const e1_dest_t *x = dst(m);
    int v = get(m, id);
    *p = 0;
    if (in_db(m, id)) {
        e1_livedb_text(x->type, (uint16_t)v, out);
        return;
    }
    switch (id) {
    case I_LABEL: label_text(out, k->label, E1_LABEL_LEN, end); break;
    case I_LABEL2: label_text(out, k->label2[0] ? k->label2 : "(label)", E1_LABEL_LEN, end); break;
    case I_UNIT: label_text(out, x->unit[0] ? x->unit : "-", E1_UNIT_LEN, end); break;
    case I_PG_TITLE: label_text(out, pg(m)->title, E1_LABEL_LEN, end); break;
    case I_SC_TITLE: label_text(out, m->s->title, E1_LABEL_LEN, end); break;
    case I_COLOUR:
        if (v < 0)
            put_s(p, "custom", end);
        else if (v < 64)
            put_s(put_i(put_s(p, "hue ", end), v % 16 + 1, 0, end), sat_name[v / 16], end);
        else
            put_s(p, grey_name[v - 64], end);
        break;
    case I_SPECIAL: put_s(p, special_name[v], end); break;
    case I_PUSH: put_s(p, push_name[v], end); break;
    case I_PCH: case I_CH: if (v) put_i(p, v, 0, end); else put_s(p, "page", end); break;
    case I_SC_CTLCH: if (v) put_i(p, v, 0, end); else put_s(p, "off", end); break;
    case I_PPORTS: case I_PORTS: put_s(p, v ? ports_name[v] : "page", end); break;
    case I_PG_PORTS: put_s(p, ports_name[v], end); break;
    case I_SC_BCAST: put_s(p, v ? ports_name[v] : "off", end); break;
    case I_MODE: case I_SC_MODE: {
        uint8_t a = mode_at(v);
        if (a >= E1_ACC_STEPS) {
            put_i(put_s(p, "steps ", end), a - E1_ACC_STEPS + 2, 0, end); /* the editor's "Steps n" */
        } else if (a == E1_ACC_SCENE) {
            put_s(put_s(p, "scene:", end), acc_name[m->s->accel], end);
        } else {
            put_s(p, acc_name[a], end);
        }
        break;
    }
    case I_RANDOM: case I_SNAP: put_s(p, v ? "in" : "out", end); break;
    case I_BIPOLAR: case I_SC_TXE: case I_SC_TXP: case I_SC_TXR: put_s(p, v ? "on" : "off", end); break;
    case I_TYPE: put_s(p, type_name[v], end); break;
    case I_DISPLAY: put_s(p, disp_name[v], end); break;
    case I_FROM: case I_TO: put_i(p, v, x->disp_dec, end); break;
    case I_PG_RND: case I_SC_LED: case I_SC_BG: put_s(put_i(p, v, 0, end), "%", end); break;
    case I_PG_GLIDE: case I_PG_RAMP: put_s(put_i(p, v, 1, end), " s", end); break;
    case I_RAMP: /* "page 0.5s" / "1.2 s" */
        if (v)
            put_s(put_i(p, v - 1, 1, end), " s", end);
        else
            put_s(put_i(put_s(p, "page ", end), pg(m)->anc_ramp, 1, end), "s", end);
        break;
    case I_SC_SAVER: if (v) put_s(put_i(p, v, 0, end), " min", end); else put_s(p, "off", end); break;
    case I_SC_ASK: put_s(p, v ? "if asked" : "on change", end); break;
    case I_DEST1: case I_DEST2: case I_PAGE: case I_SCENE: put_s(p, ">", end); break;
    case I_PASTE: put_s(p, m->has_clip ? "" : "empty", end); break;
    case I_LEARN: put_s(p, m->learn ? "send a CC" : "", end); break;
    case I_COPY: case I_CLEAR: break;
    default: put_i(p, v, 0, end); break;
    }
}

void e1_menu_row(const e1_menu_t *m, int row, char *name, char *val)
{
    int id = item_at(m, row);
    name[0] = val[0] = 0;
    if (id < 0)
        return;
    put_s(name, item_name[id], name + E1_MENU_NAME - 1);
    value(m, id, val);
}

void e1_menu_title(const e1_menu_t *m, char *buf)
{
    char *end = buf + E1_MENU_TITLE - 1, *p = buf;
    int pgn = m->ctl / E1_ENCODERS + 1, e = m->ctl % E1_ENCODERS + 1;
    if (m->level == E1_MN_PAGE || (m->level == E1_MN_TEXT && m->text == E1_TX_PAGE)) {
        put_i(put_s(p, "page ", end), pgn, 0, end);
        return;
    }
    if (m->level == E1_MN_SCENE || (m->level == E1_MN_TEXT && m->text == E1_TX_SCENE)) {
        put_s(p, "scene", end);
        return;
    }
    p = put_i(put_s(put_i(put_s(p, "P", end), pgn, 0, end), " K", end), e, 0, end);
    if (m->level == E1_MN_DEST || (m->level == E1_MN_TEXT && m->text != E1_TX_LABEL))
        put_i(put_s(p, " dest ", end), m->dest + 1, 0, end);
    else if (m->level == E1_MN_KNOB) {
        char l[E1_LABEL_LEN + 1];
        label_text(l, knob(m)->label, E1_LABEL_LEN, l + E1_LABEL_LEN);
        put_s(put_s(p, " ", end), l, end);
    } else {
        put_s(p, " label", end);
    }
}
