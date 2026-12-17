/*
 * Compagnon: the rings and the OLED (see ui.h).
 *
 * Rings (orientation from Swell, checked on the device there): LED 0 sits
 * at about 7 o'clock and the LEDs run clockwise to LED 15 at 5 o'clock.
 * The value arc uses all 16: none lit only at the bottom of the range, all
 * 16 only at the top (in output units, what is sent), the values between
 * on 1..15. Bipolar: nothing lit at the centre ((min + max + 1) / 2, the
 * anchor's default: 64, 8192), the arc grows from the top pair (7, 8) out,
 * a half (8 LEDs) only at its end. LED 15 shows white while a SWAP
 * control's Dest 2 is active, or a Random knob glides.
 *
 * Colour: the control's design RGB, gamma'd (squared) so it looks on the
 * LEDs like it does on a screen (a linear orange reads yellow), scaled so
 * the brightest channel is the level. Levels come from the scene: lit =
 * cap * (led_level / 100)^2, the unlit track = lit * (bg_level / 100)^2.
 *
 * OLED, control view:
 *   0-8    inverted header: scene + page + page title (or a flash message)
 *   11-57  4 x 4 cells, one per encoder: its label (about 5 characters),
 *          centred, with dotted lines between the columns
 *   a knob turned or pushed takes the whole screen for a moment: its full
 *   label (2x), its value (3x, 2x if wide) and a bar for the position
 * Pages view (Shift tap): the 12 page titles, then Capt Play Prst Exit
 * (tap Exit = back to the controls, hold it 1 s = leave Compagnon).
 *
 * The looper (spec/looper.md): the header's right end shows the transport
 * (hollow dot armed, solid dot recording, triangle playing, bars stopped)
 * and, in the synced modes, a dark line along its bottom for the position
 * in the bar. A recording knob's label is inverted (blinking on the beat
 * during a count-in) and its ring red; a looped knob has a line under its
 * label for the loop's position. Hold menu (Shift held): 8 items, name
 * over value, the half of the knobs last touched. A turned knob's screen
 * shows the transport icon too (top right, left of a SWAP tag).
 *
 * Phase 6 (spec/phase6.md): a Snapshot knob's ring is the morph position
 * (only the track, A / B set as white ends, until both are stored); a
 * Random knob's ring is its amount (LED 15 white while gliding). A special
 * knob held: members' rings white, the rest off, member cells inverted.
 * Presets view (Prst): P1-P16 ("--" empty), the loaded one underlined, the
 * CC 113 highlight inverted; rings: stored white, empty dim, loaded green,
 * the highlight spinning. Screensaver: an ouroboros, turning and drifting; the rings dark.
 * Random's amount / glide and the morph (its knob turned, or CC 112 / 114 /
 * 115, SysEx 15 / 16) show in the header only, lowercase ("random 120%",
 * "morph 37.0%" + a slider); while morphing, the members' cells show their
 * values.
 */
#include "ui.h"
#include "font.h"

#define W E16_DISPLAY_WIDTH
#define H E16_DISPLAY_HEIGHT
#define RING_LEDS 16
#define SWAP_LED 15
#define CELL_W 32
#define ROW0 11
#define ROW_H 13

static const e16_api_t *api;
static uint8_t *fb;

void ui_init(const e16_api_t *a)
{
    api = a;
    fb = api->display_fb();
}

/* ---- text ---- */

static char *put_s(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    *p = 0;
    return p;
}

static char *put_u(char *p, uint32_t v)
{
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        *p++ = tmp[--n];
    *p = 0;
    return p;
}

/* A label field: up to E1_LABEL_LEN bytes, NUL-padded, maybe unterminated. */
static char *put_label(char *p, const char *l)
{
    for (int i = 0; i < E1_LABEL_LEN && l[i]; i++)
        *p++ = (l[i] >= 32 && l[i] < 127) ? l[i] : '?';
    *p = 0;
    return p;
}

/* The label of the dest a control shows: label2 while a SWAP control is on
 * Dest 2 (if set), else label. */
static char *put_ctl_label(char *p, const e1_ctl_t *c, int ctl)
{
    const e1_control_t *k = &c->scene->ctl[ctl];
    if (e1_ctl_shown_dest(c, ctl) == 1 && k->label2[0])
        return put_label(p, k->label2);
    if (!k->label[0] && k->special != E1_SP_NONE)
        return put_s(p, k->special == E1_SP_SNAP ? "Snap" : "Rand");
    return put_label(p, k->label);
}

/* The OLED grid's label: on Dest 2, its short label, else its label (if
 * set); otherwise the short label when one is set, else put_ctl_label(),
 * trimmed by the cell. */
static char *put_grid_label(char *p, const e1_ctl_t *c, int ctl)
{
    const e1_control_t *k = &c->scene->ctl[ctl];
    const char *a = k->abbr;
    if (e1_ctl_shown_dest(c, ctl) == 1 && (k->abbr2[0] || k->label2[0]))
        a = k->abbr2;
    if (a[0]) {
        for (int i = 0; i < E1_ABBR_LEN && a[i]; i++)
            *p++ = (a[i] >= 32 && a[i] < 127) ? a[i] : '?';
        *p = 0;
        return p;
    }
    return put_ctl_label(p, c, ctl);
}

/* pos as a percentage with one decimal, two digits at least: "00.0%",
 * "07.5%", "100.0%" (a morph has 16384 steps: CC 115 is 14-bit) */
static char *put_pct(char *p, uint16_t pos)
{
    uint32_t t = ((uint32_t)pos * 1000u + E1_VMAX / 2) / E1_VMAX; /* tenths */
    if (t < 100u)
        *p++ = '0';
    p = put_u(p, t / 10u);
    *p++ = '.';
    *p++ = (char)('0' + t % 10u);
    return put_s(p, "%");
}

/* ---- phase 6 state ---- */

static int snap_ready(const e1_view_t *v, int page)
{
    return v->perf && (v->perf->snaps.set[page] & (E1_SNAP_A | E1_SNAP_B)) == (E1_SNAP_A | E1_SNAP_B);
}

/* A special knob held long enough: its members show (rings and grid). */
static int members_shown(const e1_view_t *v)
{
    return v->sp_held >= 0 && v->view == E1_VIEW_CONTROL && !v->touch_glide &&
           v->now_ms - v->sp_ms >= E1_SP_SHOW_MS;
}

/* ---- pixels ---- */

static void clear(void)
{
    for (int i = 0; i < E16_FB_SIZE; i++)
        fb[i] = 0;
}

static void pixel(int x, int y, int on)
{
    if (x < 0 || x >= W || y < 0 || y >= H)
        return;
    uint8_t m = (uint8_t)(1u << (y & 7));
    if (on)
        fb[(y >> 3) * W + x] |= m;
    else
        fb[(y >> 3) * W + x] &= (uint8_t)~m;
}

static void fill(int x0, int y0, int w, int h, int on)
{
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++)
            pixel(x, y, on);
}

/* The width of s at scale sc, glyphs that fit in maxw only (gaps between
 * glyphs, none after the last). */
static int text_width(const char *s, int sc, int maxw)
{
    int w = 0;
    for (; *s; s++) {
        const uint8_t *cols;
        int gw = font_glyph((uint8_t)*s, &cols);
        if (gw <= 0)
            continue;
        int add = (w ? FONT_GAP * sc : 0) + gw * sc;
        if (w + add > maxw)
            break;
        w += add;
    }
    return w;
}

/* Draws s at (x, y) at scale sc, stopping before a glyph would pass
 * x + maxw; returns the x after the last glyph drawn. */
static int text_sc(int x, int y, const char *s, int sc, int maxw, int on)
{
    int x0 = x;
    for (; *s; s++) {
        const uint8_t *cols;
        int gw = font_glyph((uint8_t)*s, &cols);
        if (gw <= 0)
            continue;
        if (x + gw * sc - x0 > maxw)
            break;
        for (int c = 0; c < gw; c++)
            for (int r = 0; r < FONT_HEIGHT; r++)
                if (cols[c] >> r & 1)
                    fill(x + c * sc, y + r * sc, sc, sc, on);
        x += (gw + FONT_GAP) * sc;
    }
    return x;
}

static int text(int x, int y, const char *s, int maxw, int on)
{
    return text_sc(x, y, s, 1, maxw, on);
}

/* Centred in [x0, x0 + w). */
static void text_centred(int x0, int w, int y, const char *s, int sc, int on)
{
    int tw = text_width(s, sc, w);
    text_sc(x0 + (w - tw) / 2, y, s, sc, w, on);
}

/* ---- rings ---- */

static int beat_on(const e1_view_t *v);
static const e1_track_t *track_of(const e1_view_t *v, int enc);

/* What the rings should show; a ring goes out whole when its checksum
 * changes (a copy of what was sent would cost 768 B of RAM), and every ring
 * once a second anyway, so a checksum collision or anything else that
 * touched the LEDs heals within a second. */
static uint8_t led_now[16][16][3];
static uint32_t ring_sum[16];
static uint32_t ring_full_ms;
static int leds_pending;
#define E1_LED_REFRESH_MS 1000u

static uint32_t ring_hash(int r) /* FNV-1a */
{
    uint32_t h = 2166136261u;
    const uint8_t *b = &led_now[r][0][0];
    for (int i = 0; i < 16 * 3; i++)
        h = (h ^ b[i]) * 16777619u;
    return h;
}

static uint32_t lit_level(const e1_scene_t *s)
{
    uint32_t p = s->led_level;
    uint32_t l = (E1_LED_CAP * p * p + 5000u) / 10000u;
    return l ? l : 1;
}

static uint32_t bg_level(const e1_scene_t *s, uint32_t lit)
{
    uint32_t p = s->bg_level;
    return (lit * p * p + 5000u) / 10000u;
}

/* rgb gamma'd (squared), the brightest channel at level; a colour darker
 * than LED_FULL (value 75 %, every stock palette colour is above) dims
 * with its value, black is off. */
#define LED_FULL 192u
static void ring_put(int r, int i, const uint8_t *rgb, uint32_t level)
{
    uint32_t top = rgb[0];
    if (rgb[1] > top)
        top = rgb[1];
    if (rgb[2] > top)
        top = rgb[2];
    uint32_t t2 = top * top, m = top < LED_FULL ? top : LED_FULL;
    level = (level * m * m + LED_FULL * LED_FULL / 2) / (LED_FULL * LED_FULL);
    for (int k = 0; k < 3; k++)
        led_now[r][i][k] = t2 ? (uint8_t)((level * rgb[k] * rgb[k] + t2 / 2) / t2) : 0;
}

static void ring_clear(int r)
{
    for (int i = 0; i < 16; i++)
        led_now[r][i][0] = led_now[r][i][1] = led_now[r][i][2] = 0;
}

/* How many of n LEDs v lights between lo and hi (lo > hi works): none
 * only at lo, all n only at hi, the values between on 1..n-1. */
static int ring_count(int32_t lo, int32_t hi, int32_t v, int n)
{
    int32_t span = hi - lo, rel = v - lo;
    if (span < 0) {
        span = -span;
        rel = -rel;
    }
    if (rel <= 0)
        return 0;
    if (rel >= span)
        return n;
    return 1 + (int)((rel - 1) * (n - 1) / (span - 1));
}

static const uint8_t c_white[3] = {255, 255, 255}, c_red[3] = {255, 0, 0}, c_green[3] = {0, 255, 40},
                     c_blue[3] = {0, 80, 255};

static void ring_control(const e1_view_t *v, int enc, uint32_t lit, uint32_t bg)
{
    const e1_ctl_t *c = v->ctl;
    int ctl = c->page * E1_ENCODERS + enc;
    const e1_control_t *k = &c->scene->ctl[ctl];
    int d = e1_ctl_shown_dest(c, ctl);
    ring_clear(enc);
    if (k->special == E1_SP_SNAP && !snap_ready(v, c->page)) { /* no morph yet: the track, A / B ends */
        uint8_t set = v->perf ? v->perf->snaps.set[c->page] : 0;
        for (int i = 0; i < RING_LEDS; i++)
            ring_put(enc, i, k->rgb, bg ? bg : 1);
        if (set & E1_SNAP_A)
            ring_put(enc, 0, c_white, lit);
        if (set & E1_SNAP_B)
            ring_put(enc, RING_LEDS - 1, c_white, lit);
        return;
    }
    if (k->special == E1_SP_NONE && !e1_dest_active(c->scene, ctl, d))
        return;
    const e1_track_t *t = track_of(v, enc);
    const uint8_t *rgb = t && (t->state == E1_TR_REC || t->state == E1_TR_COUNTIN) ? c_red : k->rgb;
    if (t && t->state == E1_TR_COUNTIN && !beat_on(v))
        rgb = k->rgb;
    uint16_t pos = c->pos[ctl * 2 + d];
    int lo = 0, hi = -1, n = e1_ctl_steps(c->scene, ctl); /* the LEDs lit */
    if (n) { /* Steps: the ring in n segments, the state's lit */
        int st = e1_step_of(n, pos);
        lo = st * RING_LEDS / n;
        hi = (st + 1) * RING_LEDS / n - 1;
    } else if (k->special != E1_SP_NONE) { /* the amount / morph position */
        hi = ring_count(0, E1_VMAX, pos, RING_LEDS) - 1;
    } else {
        const e1_dest_t *x = &k->dest[d];
        int32_t out = e1_pos_to_out(x, pos);
        if (x->dflags & E1_DF_BIPOLAR) { /* from the top pair (7, 8) out */
            int32_t mid = ((int32_t)x->min + x->max + 1) / 2;
            lo = 8 - ring_count(mid, x->min, out, RING_LEDS / 2);
            hi = 7 + ring_count(mid, x->max, out, RING_LEDS / 2);
        } else {
            hi = ring_count(x->min, x->max, out, RING_LEDS) - 1;
        }
    }
    for (int i = 0; i < RING_LEDS; i++)
        ring_put(enc, i, rgb, (i >= lo && i <= hi) ? lit : bg);
    if (k->special == E1_SP_RAND && v->perf && v->perf->g_page == c->page && v->perf->g_mask)
        ring_put(enc, SWAP_LED, c_white, lit); /* gliding */
    if (k->push == E1_PUSH_SWAP && d == 1)
        ring_put(enc, SWAP_LED, c_white, lit / 2);
}

/* A full ring; spinning: one LED runs round at full level. */
static void ring_full(const e1_view_t *v, int r, const uint8_t *rgb, uint32_t level, int spin)
{
    int at = (int)((v->now_ms / 60u) % 16u);
    for (int i = 0; i < 16; i++)
        ring_put(r, i, rgb, spin && i != at ? level / 3 : level);
}

/* Editing: knob 1 white (spinning while it changes a value), the edited
 * knob in its colour when it's on the page shown (and it isn't knob 1); the
 * text screen: its knobs dim, the one last turned lit. */
static void ring_menu(const e1_view_t *v, uint32_t lit, uint32_t bg)
{
    const e1_menu_t *m = v->menu;
    for (int r = 0; r < 16; r++)
        ring_clear(r);
    if (m->level == E1_MN_TEXT) {
        int n0, n1;
        e1_menu_text(m, 0, &n0);
        e1_menu_text(m, 1, &n1);
        for (int r = 0; r < n0 + n1 && r < 16; r++)
            ring_full(v, r, c_white, r == m->text_pos ? lit : bg, 0);
        return;
    }
    int e = m->ctl % E1_ENCODERS, here = m->ctl / E1_ENCODERS == v->ctl->page;
    if (here && e != 0)
        ring_full(v, e, m->s->ctl[m->ctl].rgb, lit, 0);
    ring_full(v, 0, here && e == 0 ? m->s->ctl[m->ctl].rgb : c_white, lit, m->editing || m->learn);
}

static void ring_hold(const e1_view_t *v, uint32_t lit, uint32_t bg)
{
    const e1_looper_t *L = v->loop;
    uint32_t dim = bg ? bg : 1;
    for (int k = 0; k < 16; k++) {
        ring_clear(k);
        int it = e1_hold_items[k];
        if (it == E1_HOLD_NONE)
            continue;
        if (it == E1_HOLD_CAPT)
            ring_full(v, k, c_red, L && L->capture ? lit : dim, L && L->capture);
        else if (it == E1_HOLD_PLAY)
            ring_full(v, k, c_green, L && L->playing ? lit : dim, L && L->playing);
        else if (it == E1_HOLD_CLR)
            ring_full(v, k, c_red, dim, 0);
        else
            ring_full(v, k, c_white, k == v->hold_touch ? lit : dim, 0);
    }
}

static void ring_pages(const e1_view_t *v, uint32_t lit, uint32_t bg)
{
    const e1_looper_t *L = v->loop;
    uint32_t dim = bg ? bg : 1;
    for (int p = 0; p < 16; p++) {
        ring_clear(p);
        if (v->confirm) { /* clear all loops? 2 no, 3 yes */
            if (p == 1)
                ring_full(v, p, c_white, lit, 0);
            else if (p == 2)
                ring_full(v, p, c_red, lit, 1);
        } else if (p < E1_PAGES) {
            const uint8_t *rgb = v->ctl->scene->ctl[p * E1_ENCODERS].rgb;
            int cur = p == v->ctl->page;
            ring_full(v, p, cur ? rgb : c_white, cur ? lit : dim, 0);
        } else if (p == 12) { /* Capt: red, spinning while armed (stock) */
            ring_full(v, p, c_red, L && L->capture ? lit : dim, L && L->capture);
        } else if (p == 13) { /* Play: green, spinning while playing */
            ring_full(v, p, c_green, L && L->playing ? lit : dim, L && L->playing);
        } else { /* Prst: blue; Exit: red, as stock's knob 16 */
            ring_full(v, p, p == 14 ? c_blue : c_red, (lit + 1) / 2, 0);
        }
    }
}

/* Presets: stored white, empty dim, the loaded one green, the highlight spinning. */
static void ring_presets(const e1_view_t *v, uint32_t lit, uint32_t bg)
{
    for (int p = 0; p < 16; p++) {
        int stored = v->presets >> p & 1u;
        int loaded = stored && p == v->preset_loaded;
        ring_full(v, p, loaded ? c_green : c_white, stored ? lit : bg ? bg : 1, p == v->preset_hl);
    }
}

/* A special knob held: its own ring, members white, the rest off. */
static void ring_members(const e1_view_t *v, uint32_t lit, uint32_t bg)
{
    const e1_ctl_t *c = v->ctl;
    for (int e = 0; e < E1_ENCODERS; e++) {
        if (e == v->sp_held) {
            ring_control(v, e, lit, bg);
            continue;
        }
        ring_clear(e);
        if (e1_perf_member(c->scene, c->page * E1_ENCODERS + e, v->sp_kind))
            ring_full(v, e, c_white, lit, 0);
    }
}

void ui_leds(const e1_view_t *v)
{
    uint32_t lit = lit_level(v->ctl->scene), bg = bg_level(v->ctl->scene, lit);
    if (v->saver) {
        uint8_t *p = &led_now[0][0][0]; /* the screensaver: the rings dark too */
        for (unsigned i = 0; i < sizeof led_now; i++)
            p[i] = 0;
    } else if (v->menu) {
        ring_menu(v, lit, bg);
    } else if (v->hold) {
        ring_hold(v, lit, bg);
    } else if (v->view == E1_VIEW_PAGES) {
        ring_pages(v, lit, bg);
    } else if (v->view == E1_VIEW_PRESETS) {
        ring_presets(v, lit, bg);
    } else if (members_shown(v)) {
        ring_members(v, lit, bg);
    } else {
        for (int e = 0; e < E1_ENCODERS; e++)
            ring_control(v, e, lit, bg);
    }
    int all = v->now_ms - ring_full_ms >= E1_LED_REFRESH_MS;
    if (all)
        ring_full_ms = v->now_ms;
    for (int r = 0; r < 16; r++) {
        uint32_t h = ring_hash(r);
        if (!all && h == ring_sum[r])
            continue;
        ring_sum[r] = h;
        for (int i = 0; i < 16; i++)
            api->leds_set(r, i, led_now[r][i][0], led_now[r][i][1], led_now[r][i][2]);
        leds_pending = 1;
    }
    ui_leds_flush();
}

void ui_leds_flush(void)
{
    if (leds_pending && api->leds_show())
        leds_pending = 0;
}

/* ---- OLED ---- */

static int g_unsaved;
static const e1_view_t *g_v;

static int beat_on(const e1_view_t *v)
{
    return v->clk ? (v->clk->pos % E1_PPQN) < E1_PPQN / 2 : (v->now_ms / 250u) & 1;
}

/* 7 x 7 icons, a byte per row (bit 6 = left) */
static const uint8_t ic_armed[7] = {0x1C, 0x22, 0x41, 0x41, 0x41, 0x22, 0x1C};
static const uint8_t ic_rec[7] = {0x1C, 0x3E, 0x7F, 0x7F, 0x7F, 0x3E, 0x1C};
static const uint8_t ic_play[7] = {0x60, 0x78, 0x7E, 0x7F, 0x7E, 0x78, 0x60};
static const uint8_t ic_stop[7] = {0x36, 0x36, 0x36, 0x36, 0x36, 0x36, 0x36};

static void icon(int x, int y, const uint8_t *rows, int on)
{
    for (int r = 0; r < 7; r++)
        for (int c = 0; c < 7; c++)
            if (rows[r] >> (6 - c) & 1)
                pixel(x + c, y + r, on);
}

/* The looper's transport icon, or 0. */
static const uint8_t *transport_icon(const e1_view_t *v)
{
    const e1_looper_t *L = v->loop;
    if (!L)
        return 0;
    if (e1_loop_busy(L))
        return ic_rec;
    if (L->capture)
        return ic_armed;
    if (e1_loop_used(L))
        return L->playing ? ic_play : ic_stop;
    return 0;
}

/* The transport icon (if any), dark on the header at x. */
static int transport(const e1_view_t *v, int x)
{
    const uint8_t *ic = transport_icon(v);
    if (ic)
        icon(x, 1, ic, 0);
    return ic != 0;
}

static void header(const char *s)
{
    fill(0, 0, W, 9, 1);
    int icon_on = g_v && transport(g_v, W - 16);
    text(2, 1, s, icon_on ? W - 20 : W - 8, 0);
    if (g_unsaved)
        fill(W - 5, 3, 3, 3, 0); /* a dark dot: unsaved */
    const e1_view_t *v = g_v;
    if (v && v->loop && v->clk && v->ctl->scene->loop_mode != E1_LM_NOSYNC && v->clk->running)
        fill(0, 8, (int)((v->clk->pos % E1_BAR) * (uint32_t)W / E1_BAR) + 1, 1, 0); /* the bar */
}

/* The track an encoder's shown dest has, or 0. */
static const e1_track_t *track_of(const e1_view_t *v, int enc)
{
    if (!v->loop)
        return 0;
    int ctl = v->ctl->page * E1_ENCODERS + enc;
    return e1_loop_track(v->loop, ctl * 2 + e1_ctl_shown_dest(v->ctl, ctl));
}

static int rec_lit(const e1_view_t *v, const e1_track_t *t)
{
    return t && (t->state == E1_TR_REC || (t->state == E1_TR_COUNTIN && beat_on(v)));
}

/* The 4 x 4 grid: dotted lines between the columns. */
static void grid_lines(void)
{
    for (int k = 1; k < 4; k++)
        for (int y = ROW0 - 1; y < H; y += 2)
            pixel(k * CELL_W - 1, y, 1);
}

/* Cell idx's text, centred between the lines (29 px at most: a pixel
 * clear of each line). */
static void cell(int idx, const char *s, int inverted)
{
    int x = (idx % 4) * CELL_W, y = ROW0 + (idx / 4) * ROW_H;
    if (inverted)
        fill(x, y - 1, CELL_W - 1, 10, 1);
    text_centred(x + 1, CELL_W - 3, y, s, 1, !inverted);
}

/* A frame round cell idx (clear of the inverted block's rows). */
static void cell_frame(int idx)
{
    int x = (idx % 4) * CELL_W, y = ROW0 + (idx / 4) * ROW_H - 2;
    fill(x, y, CELL_W - 1, 1, 1);
    fill(x, y + 11, CELL_W - 1, 1, 1);
    fill(x, y, 1, 12, 1);
    fill(x + CELL_W - 2, y, 1, 12, 1);
}

static int touch_live(const e1_view_t *v)
{
    return v->touch_ctl >= 0 && v->now_ms - v->touch_ms < E1_TOUCH_SHOW_MS &&
           v->touch_ctl / E1_ENCODERS == v->ctl->page;
}

/* Full screen: label (2x, 1x if wide), value (3x, 2x if wide), position
 * bar (from the left or the centre; Steps: in that many parts, the state's
 * filled). Top right: the transport icon and,
 * tag >= 0, a SWAP knob's dest (0 / 1); the label keeps clear of them
 * (centred on the screen if it can, else left of them). */
static void big(const e1_view_t *v, const char *l, const char *val, uint16_t pos, int bipolar, int tag, int steps)
{
    const uint8_t *ic = transport_icon(v);
    int avail = W - (tag >= 0 ? 11 : 0) - (ic ? 12 : 0);
    int sc = text_width(l, 2, 4 * W) <= avail ? 2 : 1;
    int tw = text_width(l, sc, 4 * W);
    if ((W - tw) / 2 + tw <= avail)
        text_centred(0, W, sc == 2 ? 1 : 5, l, sc, 1);
    else
        text_centred(0, avail, sc == 2 ? 1 : 5, l, sc, 1);
    if (tag >= 0) { /* which dest: a tag in the corner */
        fill(W - 9, 0, 9, 9, 1);
        text(W - 7, 1, tag ? "2" : "1", 6, 0);
    }
    if (ic)
        icon(W - (tag >= 0 ? 11 : 0) - 8, 1, ic, 1);

    if (text_width(val, 3, 4 * W) <= W)
        text_centred(0, W, 21, val, 3, 1);
    else
        text_centred(0, W, 25, val, 2, 1);

    /* the bar: 124 px inside a frame */
    const int bx = 2, bw = W - 4, by = 54, bh = 6;
    fill(0, by - 2, W, 1, 1);
    fill(0, by + bh + 1, W, 1, 1);
    fill(0, by - 2, 1, bh + 4, 1);
    fill(W - 1, by - 2, 1, bh + 4, 1);
    int n = (int)(((uint32_t)pos * (uint32_t)bw + E1_VMAX / 2) / E1_VMAX);
    if (steps) {
        int st = e1_step_of(steps, pos);
        for (int i = 1; i < steps; i++) /* the dividers, a dark pixel each side of the filled part */
            fill(bx + i * bw / steps, by, 1, bh, 1);
        int a = st ? bx + st * bw / steps + 2 : bx;
        int b = st < steps - 1 ? bx + (st + 1) * bw / steps - 2 : bx + bw - 1;
        fill(a, by, b - a + 1, bh, 1);
    } else if (bipolar) {
        int mid = bw / 2;
        int a = n < mid ? n : mid, b = n < mid ? mid : n;
        fill(bx + a, by, b - a + 1, bh, 1);
        fill(bx + mid, by - 4, 1, 2, 1); /* centre ticks */
        fill(bx + mid, by + bh + 2, 1, 2, 1);
    } else {
        fill(bx, by, n, bh, 1);
    }
}

/* A turned knob (not a special one: top_kind), full screen. */
static void oled_touch(const e1_view_t *v)
{
    const e1_ctl_t *c = v->ctl;
    int ctl = v->touch_ctl;
    const e1_control_t *k = &c->scene->ctl[ctl];
    int d = e1_ctl_shown_dest(c, ctl);
    const e1_dest_t *x = &k->dest[d];
    uint16_t pos = e1_ctl_snap(c->scene, ctl, c->pos[ctl * 2 + d]);
    char l[E1_LABEL_LEN + 1], val[E1_VALUE_LEN + 8];
    put_ctl_label(l, c, ctl);
    e1_value_text(x, pos, val);
    big(v, l, val, pos, (x->dflags & E1_DF_BIPOLAR) != 0, k->push == E1_PUSH_SWAP ? d : -1,
        e1_ctl_steps(c->scene, ctl));
}

/* A remote Random amount or morph for the current page: shown while
 * commands keep coming, over every view but the Hold menu; a newer flash
 * message wins. */
static int remote_live(const e1_view_t *v)
{
    if (!v->rmt_kind || v->now_ms - v->rmt_ms >= E1_REMOTE_SHOW_MS)
        return 0;
    return !(v->flash && v->now_ms - v->flash_ms < E1_FLASH_MS && (int32_t)(v->flash_ms - v->rmt_ms) > 0);
}

/* Random's amount / glide or the morph, live: its special knob turned,
 * or a remote CC 112 / 114 / 115. Shown in the header, the view stays.
 * E1_RMT_*, or 0. */
static int top_kind(const e1_view_t *v)
{
    if (v->view == E1_VIEW_CONTROL && touch_live(v)) {
        uint8_t sp = v->ctl->scene->ctl[v->touch_ctl].special;
        return sp == E1_SP_SNAP ? E1_RMT_MORPH : sp == E1_SP_RAND ? E1_RMT_RAND : 0;
    }
    return remote_live(v) ? v->rmt_kind : 0;
}

/* "random 120%", "random glide 1.5s", "morph 37.0%" + a slider (black on the
 * header, A at its left end, B at its right, clear of the transport icon
 * and the unsaved dot); "morph: set A/B" until both are stored. */
static void top_header(const e1_view_t *v, int kind)
{
    const e1_ctl_t *c = v->ctl;
    const e1_page_t *pg = &c->scene->page[c->page];
    char line[32], *p;
    if (kind == E1_RMT_RAND) {
        if (v->touch_glide && touch_live(v)) {
            p = put_s(line, "random glide ");
            if (!pg->rnd_glide) {
                put_s(p, "off");
            } else {
                p = put_u(p, pg->rnd_glide / 10u);
                *p++ = '.';
                *p++ = (char)('0' + pg->rnd_glide % 10u);
                put_s(p, "s");
            }
        } else {
            put_s(put_u(put_s(line, "random "), pg->rnd_amt), "%");
        }
        header(line);
        return;
    }
    uint8_t set = v->perf ? v->perf->snaps.set[c->page] : 0;
    if (!snap_ready(v, c->page)) {
        header(set & E1_SNAP_A ? "morph: set B" : set & E1_SNAP_B ? "morph: set A" : "morph: set A/B");
        return;
    }
    uint16_t pos = v->perf ? e1_snap_pos(v->perf, c->page) : 0;
    if (v->view == E1_VIEW_CONTROL && touch_live(v)) { /* the Snapshot knob turned: its position */
        int ctl = v->touch_ctl;
        pos = c->pos[ctl * 2 + e1_ctl_shown_dest(c, ctl)];
    }
    put_pct(put_s(line, "morph "), pos);
    header(line);
    const int x0 = 2 + text_width("morph 100.0%", 1, W) + 2, x1 = W - 22; /* clear of the widest text */
    fill(x0, 4, x1 - x0 + 1, 1, 0); /* the track */
    fill(x0, 2, 1, 5, 0);
    fill(x1, 2, 1, 5, 0);
    int x = x0 + (int)(((uint32_t)pos * (uint32_t)(x1 - x0) + E1_VMAX / 2) / E1_VMAX);
    fill(x - 1, 1, 3, 7, 0); /* the position */
}

/* A member's value in its cell while morphing: the unit dropped when it
 * doesn't fit. */
static void cell_value(char *l, const e1_ctl_t *c, int ctl)
{
    int d = e1_ctl_shown_dest(c, ctl);
    e1_value_text(&c->scene->ctl[ctl].dest[d], e1_ctl_snap(c->scene, ctl, c->pos[ctl * 2 + d]), l);
    int n = 0;
    while (l[n])
        n++;
    if (text_width(l, 1, 4 * W) > CELL_W - 3) /* too wide: the whole unit goes */
        while (n > 1 && (l[n - 1] < '0' || l[n - 1] > '9'))
            l[--n] = 0;
}

static void oled_control(const e1_view_t *v)
{
    const e1_ctl_t *c = v->ctl;
    const e1_scene_t *s = c->scene;
    int flashing = v->flash && v->now_ms - v->flash_ms < E1_FLASH_MS;
    int top = top_kind(v);
    if (!flashing && !top && touch_live(v)) {
        oled_touch(v);
        return;
    }
    if (members_shown(v)) { /* a special knob held: tap a knob = in / out, hold one = the page */
        if (flashing)
            header(v->flash);
        else if (v->sp_kind == E1_KIND_RAND)
            header("random: tap in/out");
        else
            header(v->sp_turn > 0 ? "release: store B" : v->sp_turn < 0 ? "release: store A" : "snap: tap in/out");
        grid_lines();
        for (int e = 0; e < E1_ENCODERS; e++) {
            int ctl = c->page * E1_ENCODERS + e;
            char l[E1_LABEL_LEN + 1];
            put_grid_label(l, c, ctl);
            cell(e, l, e != v->sp_held && e1_perf_member(s, ctl, v->sp_kind));
            if (e == v->sp_held)
                cell_frame(e);
        }
        return;
    }
    if (top && !flashing) {
        top_header(v, top);
    } else {
        char line[48], *p = line;
        if (flashing) {
            put_s(p, v->flash);
        } else {
            p = put_s(p, "S1  P");
            p = put_u(p, (uint32_t)c->page + 1);
            p = put_s(p, "  ");
            put_label(p, s->page[c->page].title);
        }
        header(line);
    }
    int vals = top == E1_RMT_MORPH && snap_ready(v, c->page); /* morphing: the members' values */
    grid_lines();
    for (int e = 0; e < E1_ENCODERS; e++) {
        char l[E1_VALUE_LEN + 8];
        int ctl = c->page * E1_ENCODERS + e;
        if (vals && e1_perf_member(s, ctl, E1_KIND_SNAP))
            cell_value(l, c, ctl);
        else
            put_grid_label(l, c, ctl);
        const e1_track_t *t = track_of(v, e);
        cell(e, l, rec_lit(v, t));
        if (t && t->state == E1_TR_LOOP) { /* the loop's position, under the label */
            int w = CELL_W - 3, n = 1 + e1_loop_progress(v->loop, t) * (w - 1) / 256;
            fill((e % 4) * CELL_W + 1, ROW0 + (e / 4) * ROW_H + 9, n, 1, 1);
        }
    }
}

/* ---- the Hold menu ---- */

static void hold_text(const e1_view_t *v, int item, char *name, char *val)
{
    static const char *const names[] = {"", "Capt", "Mode", "SMod", "STme", "Play", "BPM", "Clr", "Qntz",
                                        "Len", "Odub"};
    static const char *const modes[] = {"none", "free", "fixed"};
    const e1_scene_t *s = v->ctl->scene;
    const e1_looper_t *L = v->loop;
    char *p = val;
    put_s(name, names[item]);
    *val = 0;
    switch (item) {
    case E1_HOLD_CAPT:
        put_s(val, L && e1_loop_busy(L) ? "rec" : L && L->capture ? "on" : "off");
        break;
    case E1_HOLD_PLAY:
        put_s(val, L && L->playing ? "on" : "off");
        break;
    case E1_HOLD_MODE:
        put_s(val, modes[s->loop_mode % 3]);
        break;
    case E1_HOLD_SMOD:
        put_s(val, s->loop_smode == E1_SM_TAIL ? "tail" : "wrap");
        break;
    case E1_HOLD_STME:
        if (!s->loop_stime) {
            put_s(val, "off");
        } else {
            p = put_u(p, s->loop_stime / 100u);
            *p++ = '.';
            *p++ = (char)('0' + s->loop_stime / 10u % 10u);
            *p++ = (char)('0' + s->loop_stime % 10u);
            *p = 0;
        }
        break;
    case E1_HOLD_BPM: {
        int ext = v->clk && v->clk->ext;
        uint32_t b = ext ? v->clk->bpm_x10 : s->bpm_x10;
        put_s(name, ext ? "Ext" : "BPM");
        p = put_u(p, b / 10u);
        if (b % 10u) {
            *p++ = '.';
            *p++ = (char)('0' + b % 10u);
            *p = 0;
        }
        break;
    }
    case E1_HOLD_CLR:
        put_s(val, "hold");
        break;
    case E1_HOLD_QNTZ:
        if (s->loop_mode == E1_LM_FREE)
            put_s(val, s->loop_quant == E1_LQ_BEAT ? "beat" : "bar");
        else if (s->loop_mode == E1_LM_FIXED)
            put_s(val, s->loop_quant == E1_LQ_PHRASE ? "phr" : "bar");
        else
            put_s(val, "-");
        break;
    case E1_HOLD_LEN:
        if (s->loop_mode != E1_LM_FIXED) {
            put_s(val, "-");
        } else {
            p = put_u(p, s->loop_len % 4u ? s->loop_len : s->loop_len / 4u);
            put_s(p, s->loop_len % 4u ? "bt" : "bar");
        }
        break;
    case E1_HOLD_ODUB:
        put_s(val, s->loop_mode != E1_LM_FIXED ? "-" : s->loop_odub ? "on" : "off");
        break;
    default:
        break;
    }
}

static void oled_hold(const e1_view_t *v)
{
    char line[48], *p = line;
    if (v->flash && v->now_ms - v->flash_ms < E1_FLASH_MS) {
        put_s(p, v->flash);
    } else {
        p = put_s(p, "looper ");
        p = put_u(p, v->loop ? e1_loop_free_s(v->loop) : 0);
        p = put_s(p, "s  ");
        p = put_u(p, (uint32_t)(v->loop ? e1_loop_used(v->loop) : 0));
        put_s(p, "/32");
    }
    header(line);
    grid_lines();
    for (int i = 0; i < 8; i++) {
        int k = v->hold_half * 8 + i, it = e1_hold_items[k];
        if (it == E1_HOLD_NONE)
            continue;
        char name[8], val[12];
        hold_text(v, it, name, val);
        int x = (i % 4) * CELL_W, y = i < 4 ? 13 : 39;
        int inv = k == v->hold_touch;
        if (inv)
            fill(x, y - 1, CELL_W - 1, 9, 1);
        text_centred(x + 1, CELL_W - 3, y, name, 1, !inv);
        text_centred(x + 1, CELL_W - 3, y + 11, val, 1, 1);
    }
}

/* Editing (menu.h): rows under the title, the cursor's inverted; while
 * changing, only its value is (boxed). A scroll bar when it doesn't fit.
 * The text screen: the characters at double size in a row of slots, the
 * one last turned underlined; a label's short label below it. */
#define MN_ROW0 10
#define MN_ROW_H 9
#define MN_SLOT 12

static void menu_text(const e1_menu_t *m)
{
    int n0 = 0;
    for (int f = 0; f < 2; f++) {
        int len;
        const char *b = e1_menu_text(m, f, &len);
        if (!b)
            continue;
        int y = f ? 40 : 13;
        if (f)
            text(4 + len * MN_SLOT + 6, y + 4, "grid", 40, 1);
        for (int i = 0; i < len; i++) {
            char c[2] = {b[i] ? b[i] : ' ', 0};
            int x = 4 + i * MN_SLOT, on = m->text_pos == (f ? n0 + i : i);
            text_centred(x, MN_SLOT - 1, y, c, 2, 1);
            if (on)
                fill(x, y + 18, MN_SLOT - 2, 2, 1);
            else
                for (int px = x; px < x + MN_SLOT - 2; px += 2)
                    pixel(px, y + 18, 1);
        }
        n0 = len;
    }
}

static void oled_menu(const e1_view_t *v)
{
    const e1_menu_t *m = v->menu;
    char t[E1_MENU_TITLE];
    if (v->flash && v->now_ms - v->flash_ms < E1_FLASH_MS) {
        header(v->flash);
    } else {
        e1_menu_title(m, t);
        header(t);
    }
    if (m->level == E1_MN_TEXT) {
        menu_text(m);
        return;
    }
    int rows = e1_menu_rows(m);
    for (int i = 0; i < E1_MENU_ROWS && m->top + i < rows; i++) {
        int r = m->top + i, y = MN_ROW0 + i * MN_ROW_H, cur = r == m->cur;
        char n[E1_MENU_NAME], val[E1_MENU_VALUE];
        e1_menu_row(m, r, n, val);
        int inv = cur && !m->editing, vw = text_width(val, 1, 70), vx = W - 5 - vw;
        if (inv)
            fill(0, y, W - 3, MN_ROW_H, 1);
        text(2, y + 1, n, 56, !inv);
        if (cur && m->editing) {
            fill(vx - 3, y, vw + 6, MN_ROW_H, 1);
            text(vx, y + 1, val, 70, 0);
        } else {
            text(vx, y + 1, val, 70, !inv);
        }
    }
    if (rows > E1_MENU_ROWS) { /* the scroll bar */
        int span = H - MN_ROW0, len = span * E1_MENU_ROWS / rows;
        fill(W - 1, MN_ROW0 + span * m->top / rows, 1, len < 3 ? 3 : len, 1);
    }
}

static void oled_pages(const e1_view_t *v)
{
    const e1_ctl_t *c = v->ctl;
    const e1_looper_t *L = v->loop;
    if (v->confirm) {
        header("clear all loops?");
        grid_lines();
        cell(1, "no", 0);
        cell(2, "yes", 1);
        return;
    }
    if (v->flash && v->now_ms - v->flash_ms < E1_FLASH_MS)
        header(v->flash);
    else
        header("S1  pages");
    grid_lines();
    for (int p = 0; p < E1_PAGES; p++) {
        char l[E1_LABEL_LEN + 1];
        put_label(l, c->scene->page[p].title);
        cell(p, l, p == c->page);
    }
    /* Capt reads End while something records (stock); inverted = on */
    cell(12, L && e1_loop_busy(L) ? "End" : "Capt", L && L->capture);
    cell(13, "Play", L && L->playing);
    cell(14, "Prst", 0);
    cell(15, "Exit", 0);
}

/* Presets: the slot's name (SysEx 32), else P1-P16, "--" if empty and
 * unnamed (the ring tells stored from empty); the CC 113 highlight
 * inverted, the loaded one underlined. */
static void oled_presets(const e1_view_t *v)
{
    if (v->flash && v->now_ms - v->flash_ms < E1_FLASH_MS)
        header(v->flash);
    else
        header("presets: hold=store");
    grid_lines();
    for (int p = 0; p < E1_PRESETS; p++) {
        char l[E1_PNAME_LEN + 1];
        int stored = v->presets >> p & 1u;
        const char *nm = v->perf ? v->perf->snaps.names[p] : "";
        if (nm[0]) {
            int i = 0;
            for (; i < E1_PNAME_LEN && nm[i]; i++)
                l[i] = nm[i];
            l[i] = 0;
        } else if (stored) {
            put_u(put_s(l, "P"), (uint32_t)p + 1);
        } else {
            put_s(l, "--");
        }
        cell(p, l, p == v->preset_hl);
        if (stored && p == v->preset_loaded)
            fill((p % 4) * CELL_W + 4, ROW0 + (p / 4) * ROW_H + 9, CELL_W - 9, 1, 1);
    }
}

/* ---- the screensaver: an ouroboros, turning, drifting ---- */

/* Larger than the screen: a wavy loop (~60-150 px across) that drifts and
 * slowly changes shape, the snake sliding along it; the screen shows a
 * part at a time, big enough for its scales. */
#define OURO_N 64            /* the loop's samples, round its centre */
#define OURO_R0 (56 * 16)    /* its mean radius, 1/16 px */
#define OURO_GAP 3072        /* the tail's tip, ahead of the head (the loop = 65536): in the mouth */
#define OURO_NECK 168        /* the body's half width at the neck, 1/16 px (10.5 px) */
#define OURO_TIP 40
#define OURO_LAP_MS 30000u   /* once round the loop */
#define HU(x) ((x) * 21 / 2)  /* the head's units: the neck's half width / 16, 1/16 px */

/* sin(a) * 1024, a turn = 1024 (Bhaskara I's approximation, within 0.2 %). */
static int32_t isin(int32_t a)
{
    a &= 1023;
    int neg = a >= 512;
    if (neg)
        a -= 512;
    int32_t p = a * (512 - a);
    int32_t s = (p << 14) / (1310720 - 4 * p);
    return neg ? -s : s;
}

/* atan2(y, x), a turn = 65536 (within ~0.2 deg). */
static int32_t iatan2(int32_t y, int32_t x)
{
    int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, a;
    if (!ax && !ay)
        return 0;
    int steep = ay > ax;
    int32_t t = steep ? ax * 4096 / ay : ay * 4096 / ax; /* tan, Q12, 0..1 */
    a = (8192 * t + 2847 * (t * (4096 - t) / 4096)) / 4096;
    if (steep)
        a = 16384 - a;
    if (x < 0)
        a = 32768 - a;
    return (y < 0 ? -a : a) & 0xFFFF;
}

static uint32_t isqrt(uint32_t n)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > n)
        b >>= 2;
    while (b) {
        if (n >= r + b) {
            n -= r + b;
            r = (r >> 1) + b;
        } else {
            r >>= 1;
        }
        b >>= 2;
    }
    return r;
}

/* One pixel of the body, drawn as an engraving: dark, the scales' free
 * edges lit, shingled from the head back. 4 rows round the visible half,
 * packed toward the sides as on a cylinder; smaller toward the tail.
 * a: along the body from the head, v: across (-w..w), w: the half width;
 * all 1/16 px. */
static int ouro_skin(int32_t a, int32_t v, int32_t w)
{
    int32_t c = v * 1024 / w, c4 = (c * c >> 10) * (c * c >> 10) >> 10;
    int32_t s = c + c4 * c / 1024 * 584 / 1024 + 1608; /* ~ asin: round the body, 0..3216 */
    int32_t k = s / 804;                         /* the row */
    k = k > 3 ? 3 : k;
    int32_t e = (s - k * 804 - 402) * 1024 / 402; /* across the row, -1024..1024 */
    e = e < 0 ? -e : e;
    int32_t rh = 402 * w / (1024 + 2918 * c4 / 1024); /* half a row, 1/16 px */
    int32_t p = w * 3 / 5;                       /* a scale's length */
    if (p < 48)
        p = 48;
    int32_t ar = p * 5 / 8;                      /* its round edge: half an ellipse, ar along, the row across */
    int32_t du = (a + (k & 1) * p / 2 + 4096 * p) % p - (p - ar);
    if (du < 0)
        return 0;
    du = du * 1024 / ar;
    int32_t n = (int32_t)isqrt((uint32_t)(du * du + e * e)) - 820, th = 12 * 2048 / (ar + rh);
    return n > -th && n < th;
}

/* The loop this frame: its radius r (1/16 px) at angle i * 1024 / OURO_N
 * round the centre, how much of a step across it is a step out (nf, Q10:
 * r / |r, r'|), and the length along it from angle 0 (len, 1/16 px). */
typedef struct {
    int32_t cx, cy;          /* the centre, 1/16 px */
    int16_t r[OURO_N + 1], nf[OURO_N + 1], len[OURO_N + 1];
    int32_t rin, rout;       /* no body nearer the centre / farther than these */
    int32_t total;           /* round the loop, 1/16 px */
} ouro_t;

/* The loop's radius at angle a (a turn = 1024), time t: three slow waves. */
static int32_t ouro_rad(int32_t a, uint32_t t)
{
    return OURO_R0 + (9 * 16 * isin(a + (int32_t)(t / 97u)) + 13 * 16 * isin(2 * a + (int32_t)(t / 61u)) +
                      8 * 16 * isin(3 * a - (int32_t)(t / 43u))) / 1024;
}

static void ouro_shape(ouro_t *o, uint32_t t)
{
    o->cx = 64 * 16 + 36 * 16 * isin((int32_t)(t / 47u)) / 1024;
    o->cy = 32 * 16 + 26 * 16 * isin((int32_t)(t / 31u)) / 1024;
    int32_t rmin = 1 << 20, rmax = 0, nfmin = 1024;
    for (int i = 0; i <= OURO_N; i++)
        o->r[i] = (int16_t)ouro_rad(i * 1024 / OURO_N, t);
    int32_t len = 0, mp = 0;
    for (int i = 0; i <= OURO_N; i++) {
        int32_t r = o->r[i];
        int32_t d = o->r[i < OURO_N ? i + 1 : 1] - o->r[i > 0 ? i - 1 : OURO_N - 1];
        int32_t dr = d * OURO_N / 2 * 163 / 1024;        /* dr / d(angle in radians): / (2 * 2 pi / N) */
        int32_t m = (int32_t)isqrt((uint32_t)(r * r + dr * dr));
        o->nf[i] = (int16_t)(r * 1024 / m);
        if (i > 0) /* a step's length: the mean of both ends' |r, r'| times 2 pi / N */
            len += (mp + m) * 3217 / 1024 / OURO_N;
        o->len[i] = (int16_t)len;
        mp = m;
        rmin = r < rmin ? r : rmin;
        rmax = r > rmax ? r : rmax;
        nfmin = o->nf[i] < nfmin ? o->nf[i] : nfmin;
    }
    o->total = o->len[OURO_N];
    int32_t across = HU(20) * 1024 / nfmin + 16; /* the head's half width */
    o->rin = rmin - across;
    o->rin = o->rin < 0 ? 0 : o->rin;
    o->rout = rmax + across;
}

/* Linear between samples; a: a turn = 65536. */
static int32_t ouro_at(const int16_t *tab, int32_t a)
{
    int32_t i = a * OURO_N >> 16, f = (a * OURO_N) & 0xFFFF;
    return tab[i] + ((tab[i + 1] - tab[i]) * f >> 16);
}

/* The angle (a turn = 65536) where the length along the loop is l. */
static int32_t ouro_angle(const ouro_t *o, int32_t l)
{
    int i = 0;
    while (i < OURO_N - 1 && o->len[i + 1] <= l)
        i++;
    int32_t step = o->len[i + 1] - o->len[i];
    return i * (65536 / OURO_N) + (step ? (l - o->len[i]) * (65536 / OURO_N) / step : 0);
}

/* The loop's point l along it, 1/16 px. */
static void ouro_point(const ouro_t *o, int32_t l, int32_t *x, int32_t *y)
{
    int32_t a = ouro_angle(o, l), r = ouro_at(o->r, a);
    *x = o->cx + r * isin((a >> 6) + 256) / 1024;
    *y = o->cy + r * isin(a >> 6) / 1024;
}

/* The head, drawn as the body: its outline traced from profiles across it
 * (half units of the neck's half width / 8: 21 / 2 1/16 px), front to back
 * along x, out (the loop's outside) along y. */
static const int8_t head_top[][2] = {{-8, 16}, {2, 19}, {12, 22}, {22, 22}, {32, 18}, {41, 12}, {47, 9}, {50, 6}};
static const int8_t head_lip[][2] = {{24, 1}, {40, 3}, {50, 4}};                      /* the upper jaw's lip */
static const int8_t head_low[][2] = {{24, 1}, {42, -8}};                              /* the lower jaw's */
static const int8_t head_bot[][2] = {{-8, -16}, {2, -19}, {14, -22}, {28, -19}, {42, -13}};

/* A profile's y at x, held flat past its ends; 1/16 px. */
static int32_t head_at(const int8_t (*t)[2], int n, int32_t x)
{
    if (x <= HU(t[0][0]))
        return HU(t[0][1]);
    for (int i = 1; i < n; i++)
        if (x <= HU(t[i][0])) {
            int32_t x0 = HU(t[i - 1][0]), y0 = HU(t[i - 1][1]), x1 = HU(t[i][0]), y1 = HU(t[i][1]);
            return y0 + (y1 - y0) * (x - x0) / (x1 - x0);
        }
    return HU(t[n - 1][1]);
}
#define HEAD_AT(t, x) head_at(t, (int)(sizeof t / sizeof t[0]), x)

static int head_fang(int32_t x, int32_t y)
{
    int32_t dx = x - HU(40);
    dx = dx < 0 ? -dx : dx;
    return dx < HU(2) && y < HEAD_AT(head_lip, x) && y > HU(-3) + dx * 3;
}

/* Inside the head (not its open mouth)? Past its back, as at its back. */
static int head_in(int32_t x, int32_t y)
{
    if (x > HU(50) || y > HEAD_AT(head_top, x))
        return 0;
    if (x <= HU(24))
        return y >= HEAD_AT(head_bot, x);
    if (y >= HEAD_AT(head_lip, x) || head_fang(x, y))
        return 1;                                    /* the upper jaw, its fang */
    return x <= HU(42) && y >= HEAD_AT(head_bot, x) && y <= HEAD_AT(head_low, x);
}

static int head_near(int32_t x, int32_t y, int32_t cx, int32_t cy, int32_t r)
{
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

/* One pixel of the head: x ahead of its back, y out; 1/16 px. Dark,
 * outlined; an eye under a heavy brow, a nostril, the lip scales, a fang;
 * the body's scales on its neck. */
static int head_px(int32_t x, int32_t y)
{
    const int32_t ex = HU(20), ey = HU(10); /* the eye */
    if (!head_in(x + 16, y) || !head_in(x - 16, y) || !head_in(x, y + 16) || !head_in(x, y - 16) || head_fang(x, y))
        return 1;
    if (head_near(x, y, ex, ey, HU(3)))
        return 1; /* the pupil */
    if (head_near(x, y, ex, ey, HU(6)))
        return !head_near(x, y, ex, ey, HU(5)); /* the eye's ring */
    if (head_near(x, y, ex, ey, HU(10)) && y > ey + HU(2))
        return !head_near(x, y, ex, ey, HU(8)); /* the brow */
    if (head_near(x, y, ex, ey, HU(8)))
        return 0;
    int32_t m = y - HU(1) - (x - HU(24)) * 3 / 10;
    if (x > HU(12) && x <= HU(24) && m > -12 && m < 12)
        return 1; /* the mouth's corner, running back */
    if (head_near(x, y, HU(45), HU(7), HU(1)))
        return 1; /* the nostril */
    if (head_near(x, y, HU(45), HU(7), HU(3)))
        return 0;
    int32_t lip = HEAD_AT(head_lip, x), low = HEAD_AT(head_low, x);
    if (x > HU(26) && y > lip && y < lip + HU(4))
        return y > lip + HU(3) || (x % HU(5)) < 12; /* the lip scales */
    if (x < HU(10)) /* the neck: the body's scales */
        return y > 16 - OURO_NECK && y < OURO_NECK - 16 && ouro_skin(-x, y, OURO_NECK);
    if (y < (x < HU(24) ? HU(1) + (x - HU(24)) * 3 / 10 : low)) /* the cheek and jaw: hatched along the jaw */
        return (y - HEAD_AT(head_bot, x)) % HU(4) < 12 && x % HU(9) > 16;
    return 0;
}

/* The snake: the head (at lh along the loop) leading, aimed at the tail's
 * tip, which it holds in its mouth; the body behind; 1/16 px. */
static void ouro_draw(const ouro_t *o, int32_t lh)
{
    const int32_t body = o->total - o->total * OURO_GAP / 65536;
    int32_t hx, hy, tx, ty;
    ouro_point(o, lh, &hx, &hy);
    ouro_point(o, (lh + o->total - body) % o->total, &tx, &ty);
    int32_t f = iatan2(ty - hy, tx - hx) >> 6, hc = isin(f + 256), hs = isin(f);
    for (int py = 0; py < H; py++) {
        int32_t dy = py * 16 + 8 - o->cy;
        for (int px = 0; px < W; px++) {
            int32_t ux = px * 16 + 8 - hx, uy = py * 16 + 8 - hy; /* the head's frame */
            if (ux > -HU(52) && ux < HU(52) && uy > -HU(52) && uy < HU(52)) {
                int32_t x = (ux * hc + uy * hs) / 1024, y = (ux * hs - uy * hc) / 1024;
                if (x >= HU(-10) && head_in(x, y)) {
                    pixel(px, py, head_px(x, y));
                    continue;
                }
            }
            if (dy > o->rout || dy < -o->rout)
                continue;
            int32_t dx = px * 16 + 8 - o->cx;
            int32_t d2 = dx * dx + dy * dy;
            if (d2 < o->rin * o->rin || d2 > o->rout * o->rout)
                continue;
            int32_t a = iatan2(dy, dx);
            int32_t sl = lh - ouro_at(o->len, a); /* behind the head, along the loop */
            if (sl < 0)
                sl += o->total;
            int32_t v = ((int32_t)isqrt((uint32_t)d2) - ouro_at(o->r, a)) * ouro_at(o->nf, a) / 1024;
            if (sl > body)
                continue;
            int32_t q = sl * 1024 / body; /* thick most of the way, thin toward the tail: 1 - q^2 */
            int32_t w = OURO_NECK - (OURO_NECK - OURO_TIP) * (q * q / 1024) / 1024;
            if (v <= -w || v >= w)
                continue;
            int on = w < 40 || v <= 28 - w || v >= w - 16; /* the outline, heavier inside; the tail's end solid */
            pixel(px, py, on || (w >= 56 && ouro_skin(sl, v, w)));
        }
    }
}

/* A snake round a wavy loop, its tail's tip in its open mouth: it slides
 * round once in 30 s while the loop drifts (48 s across, 32 s up and down)
 * and changes shape (waves of 1-3 a turn, ~40-100 s each), so no pixel
 * stays lit. Angles grow clockwise on the screen; the head leads. */
static void oled_saver(const e1_view_t *v)
{
    uint32_t t = v->now_ms;
    ouro_t loop, *o = &loop;
    ouro_shape(o, t);
    ouro_draw(o, (int32_t)((uint64_t)(t % OURO_LAP_MS) * (uint32_t)o->total / OURO_LAP_MS));
}

void ui_oled(const e1_view_t *v)
{
    clear();
    g_unsaved = v->unsaved;
    g_v = v;
    if (v->saver)
        oled_saver(v);
    else if (v->menu)
        oled_menu(v);
    else if (v->hold)
        oled_hold(v);
    else if (v->view == E1_VIEW_PAGES)
        oled_pages(v);
    else if (v->view == E1_VIEW_PRESETS)
        oled_presets(v);
    else
        oled_control(v);
    if (!v->menu && !v->saver && !v->hold && v->view != E1_VIEW_CONTROL && remote_live(v))
        top_header(v, v->rmt_kind); /* over the pages / presets header */
    api->display_present();
}
