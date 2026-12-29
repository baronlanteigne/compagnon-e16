/* Compagnon core: the data model (model.h has the contract). */
#include "model.h"

uint16_t e1_type_max(uint8_t type)
{
    return type == E1_T_CC14 ? 16383u : 127u;
}

uint8_t e1_dest_channel(const e1_scene_t *s, int c, int d)
{
    uint8_t ch = s->ctl[c].dest[d].channel;
    if (ch == 0)
        ch = s->page[c / E1_ENCODERS].channel;
    if (ch < 1 || ch > 16)
        ch = 1;
    return (uint8_t)(ch - 1);
}

uint8_t e1_dest_ports(const e1_scene_t *s, int c, int d)
{
    uint8_t p = s->ctl[c].dest[d].ports;
    if (p == 0)
        p = s->page[c / E1_ENCODERS].ports;
    return (uint8_t)(p & E1_PORT_ALL);
}

uint8_t e1_push_channel(const e1_scene_t *s, int c)
{
    uint8_t ch = E1_ROUTE_CH(s->ctl[c].push_route);
    if (ch == 0)
        ch = s->page[c / E1_ENCODERS].channel;
    if (ch < 1 || ch > 16)
        ch = 1;
    return (uint8_t)(ch - 1);
}

uint8_t e1_push_ports(const e1_scene_t *s, int c)
{
    uint8_t p = E1_ROUTE_PORTS(s->ctl[c].push_route);
    if (p == 0)
        p = s->page[c / E1_ENCODERS].ports;
    return (uint8_t)(p & E1_PORT_ALL);
}

uint8_t e1_ctl_accel(const e1_scene_t *s, int c)
{
    uint8_t a = s->ctl[c].accel;
    if (a == E1_ACC_SCENE || a >= E1_ACC_COUNT)
        a = s->accel;
    if (a == E1_ACC_SCENE || a >= E1_ACC_COUNT)
        a = E1_ACC_ACC0;
    return a;
}

int e1_ctl_steps(const e1_scene_t *s, int c)
{
    const e1_control_t *k = &s->ctl[c];
    if (k->special != E1_SP_NONE || k->accel < E1_ACC_STEPS || k->accel >= E1_ACC_COUNT)
        return 0;
    return k->accel - E1_ACC_STEPS + 2;
}

int e1_step_of(int n, uint16_t pos)
{
    int i = (int)((uint32_t)pos * (uint32_t)n / (E1_VMAX + 1u));
    return i < n ? i : n - 1;
}

uint16_t e1_step_pos(int n, int state)
{
    if (state <= 0 || n < 2)
        return 0;
    if (state >= n - 1)
        return (uint16_t)E1_VMAX;
    return (uint16_t)(((uint32_t)state * E1_VMAX + (uint32_t)(n - 1) / 2) / (uint32_t)(n - 1));
}

uint16_t e1_ctl_snap(const e1_scene_t *s, int c, uint16_t pos)
{
    int n = e1_ctl_steps(s, c);
    return n ? e1_step_pos(n, e1_step_of(n, pos)) : pos;
}

int e1_dest_active(const e1_scene_t *s, int c, int d)
{
    uint8_t t = s->ctl[c].dest[d].type;
    if (s->ctl[c].special != E1_SP_NONE)
        return 0; /* a special knob sends nothing */
    return t != E1_T_OFF && t < E1_T_COUNT && e1_dest_ports(s, c, d) != 0;
}

static int32_t div_round(int32_t n, int32_t d) /* d > 0 */
{
    return n >= 0 ? (n + d / 2) / d : -((-n + d / 2) / d);
}

uint16_t e1_pos_to_out(const e1_dest_t *d, uint16_t pos)
{
    if (pos > E1_VMAX)
        pos = E1_VMAX;
    int32_t span = (int32_t)d->max - (int32_t)d->min; /* |span| <= 16383 */
    return (uint16_t)((int32_t)d->min + div_round(span * (int32_t)pos, (int32_t)E1_VMAX));
}

uint16_t e1_out_to_pos(const e1_dest_t *d, uint16_t out)
{
    int32_t span = (int32_t)d->max - (int32_t)d->min;
    if (span == 0)
        return 0;
    int32_t rel = (int32_t)out - (int32_t)d->min;
    if (span < 0) {
        span = -span;
        rel = -rel;
    }
    if (rel <= 0)
        return 0;
    if (rel >= span)
        return (uint16_t)E1_VMAX;
    return (uint16_t)div_round(rel * (int32_t)E1_VMAX, span);
}

static int put_int(char *buf, int32_t v, int plus)
{
    char tmp[8];
    int n = 0, k = 0;
    if (v < 0) {
        buf[k++] = '-';
        v = -v;
    } else if (plus && v > 0) {
        buf[k++] = '+';
    }
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v && n < 7);
    while (n)
        buf[k++] = tmp[--n];
    buf[k] = 0;
    return k;
}

static int32_t scale(uint16_t pos, int32_t top)
{
    if (pos > E1_VMAX)
        pos = E1_VMAX;
    return div_round((int32_t)pos * top, (int32_t)E1_VMAX);
}

/* v / 10^dec with dec decimals: put_fixed(-125, 1) = "-12.5" */
static int put_fixed(char *buf, int32_t v, int dec, int plus)
{
    static const int32_t p10[4] = {1, 10, 100, 1000};
    if (dec <= 0)
        return put_int(buf, v, plus);
    int k = 0;
    if (v < 0) {
        buf[k++] = '-';
        v = -v;
    } else if (plus && v > 0) {
        buf[k++] = '+';
    }
    k += put_int(buf + k, v / p10[dec], 0);
    buf[k++] = '.';
    int32_t f = v % p10[dec];
    for (int i = dec - 1; i >= 0; i--) {
        buf[k + i] = (char)('0' + f % 10);
        f /= 10;
    }
    k += dec;
    buf[k] = 0;
    return k;
}

static int custom_text(const e1_dest_t *d, uint16_t pos, char *buf)
{
    if (pos > E1_VMAX)
        pos = E1_VMAX;
    int32_t lo = d->disp_lo, hi = d->disp_hi;
    int32_t v = lo + div_round((hi - lo) * (int32_t)pos, (int32_t)E1_VMAX);
    int plus = (d->dflags & E1_DF_BIPOLAR) || lo < 0 || hi < 0;
    int k = put_fixed(buf, v, d->disp_dec > 3 ? 3 : d->disp_dec, plus);
    for (int i = 0; i < E1_UNIT_LEN && d->unit[i]; i++)
        buf[k++] = (d->unit[i] >= 32 && d->unit[i] < 127) ? d->unit[i] : '?';
    buf[k] = 0;
    return k;
}

/* Live's fader (0..1 = 0..16383 here): from 0.4 up, dB = 40 * fader - 34;
 * below, these points joined by lines, within 0.05 dB of what Live's own
 * M4L.api.dB2Value patch gives. The editor's codec has the same ones. */
#define LIVE_BEND 6553
static const uint16_t live_x[] = {0, 185, 240, 353, 486, 928, 1400, 1907, 2344, 2815, 3197, 3610, 4064, 4573,
                                  4956, 5388, 5898, 6200, LIVE_BEND};
static const int8_t live_db[] = {-70, -66, -65, -63, -61, -56, -51, -46, -42, -38, -35, -32, -29, -26,
                                 -24, -22, -20, -19, -18};
#define LIVE_CC7 129 /* 16383 / 127 */

int e1_livedb(uint8_t type, uint16_t out)
{
    int32_t x = type == E1_T_CC14 ? out : (int32_t)out * LIVE_CC7;
    if (x >= (int32_t)E1_VMAX)
        return E1_LIVEDB_MAX;
    if (x >= LIVE_BEND)
        return (int)(div_round(400 * x, (int32_t)E1_VMAX) - 340);
    int i = 0;
    while (x >= live_x[i + 1])
        i++;
    return (int)(10 * live_db[i] + div_round(10 * (live_db[i + 1] - live_db[i]) * (x - live_x[i]),
                                             live_x[i + 1] - live_x[i]));
}

uint16_t e1_livedb_out(uint8_t type, int db10)
{
    int32_t x;
    if (db10 <= E1_LIVEDB_MIN)
        return 0;
    if (db10 >= E1_LIVEDB_MAX)
        return e1_type_max(type);
    if (db10 >= -180) {
        x = div_round((int32_t)(db10 + 340) * (int32_t)E1_VMAX, 400);
    } else {
        int i = 0;
        while (db10 >= 10 * live_db[i + 1])
            i++;
        x = live_x[i] + div_round((int32_t)(db10 - 10 * live_db[i]) * (live_x[i + 1] - live_x[i]),
                                  10 * (live_db[i + 1] - live_db[i]));
    }
    return (uint16_t)(type == E1_T_CC14 ? x : div_round(x, LIVE_CC7));
}

int e1_livedb_text(uint8_t type, uint16_t out, char *buf)
{
    const char *s = out ? "dB" : "-inf";
    int k = out ? put_fixed(buf, e1_livedb(type, out), 1, 1) : 0;
    while (*s)
        buf[k++] = *s++;
    buf[k] = 0;
    return k;
}

int e1_value_text(const e1_dest_t *d, uint16_t pos, char *buf)
{
    static const int32_t tops[4] = {127, 100, 1000, 9999};
    switch (d->display) {
    case E1_DISP_127:
    case E1_DISP_100:
    case E1_DISP_1000:
    case E1_DISP_9999: {
        int32_t top = tops[d->display];
        if (d->dflags & E1_DF_BIPOLAR)
            return put_int(buf, scale(pos, top) - (top + 1) / 2, 1);
        return put_int(buf, scale(pos, top), 0);
    }
    case E1_DISP_CUSTOM:
        return custom_text(d, pos, buf);
    case E1_DISP_ONOFF: {
        const char *s = pos >= E1_VMAX / 2 + 1 ? "on" : "off";
        int k = 0;
        while (s[k]) {
            buf[k] = s[k];
            k++;
        }
        buf[k] = 0;
        return k;
    }
    case E1_DISP_RAW:
        return put_int(buf, e1_pos_to_out(d, pos), 0);
    case E1_DISP_LIVEDB:
        return e1_livedb_text(d->type, e1_pos_to_out(d, pos), buf);
    default:
        return put_int(buf, scale(pos, 127), 0);
    }
}

static int clamp8(uint8_t *v, uint8_t lo, uint8_t hi, uint8_t fallback)
{
    if (*v < lo || *v > hi) {
        *v = fallback;
        return 1;
    }
    return 0;
}

static int clamp16(uint16_t *v, uint16_t hi)
{
    if (*v > hi) {
        *v = hi;
        return 1;
    }
    return 0;
}

static int sanitize_text(char *l, int len)
{
    int n = 0, end = 0;
    for (int i = 0; i < len; i++) {
        if (end) {
            if (l[i]) {
                l[i] = 0;
                n++;
            }
        } else if (l[i] == 0) {
            end = 1;
        } else if (l[i] < 32 || l[i] > 126) {
            l[i] = '?';
            n++;
        }
    }
    return n;
}

int e1_scene_sanitize(e1_scene_t *s)
{
    int n = sanitize_text(s->title, E1_LABEL_LEN);
    n += clamp8(&s->accel, 0, E1_ACC_COUNT - 1, E1_ACC_ACC0);
    if (s->accel == E1_ACC_SCENE || s->accel >= E1_ACC_STEPS) { /* never SCENE or Steps */
        s->accel = E1_ACC_ACC0;
        n++;
    }
    n += clamp8(&s->tx_entry, 0, 1, 0);
    n += clamp8(&s->tx_page, 0, 1, 0);
    n += clamp8(&s->tx_preset, 0, 1, 0);
    n += clamp8(&s->pc_channel, 0, 16, 0);
    n += clamp8(&s->bcast_ports, 0, E1_PORT_ALL, E1_PORT_ALL);
    n += clamp8(&s->led_level, 1, 100, E1_LED_DEFAULT);
    n += clamp8(&s->bg_level, 0, 100, E1_BG_DEFAULT);
    n += clamp8(&s->loop_mode, 0, E1_LM_COUNT - 1, E1_LM_NOSYNC);
    n += clamp8(&s->loop_quant, 0, E1_LQ_COUNT - 1, E1_LQ_BAR);
    n += clamp8(&s->loop_len, 1, E1_LOOP_LEN_MAX, E1_LOOP_LEN_DEFAULT);
    n += clamp8(&s->loop_odub, 0, 1, 0);
    n += clamp8(&s->loop_stime, 0, E1_STIME_MAX, E1_STIME_DEFAULT);
    n += clamp8(&s->loop_smode, 0, E1_SM_COUNT - 1, E1_SM_WRAP);
    if (s->bpm_x10 < E1_BPM_MIN || s->bpm_x10 > E1_BPM_MAX) {
        s->bpm_x10 = E1_BPM_DEFAULT;
        n++;
    }
    n += clamp8(&s->ssaver, 0, E1_SSAVER_MAX, E1_SSAVER_DEFAULT);
    n += clamp8(&s->state_ask, 0, 1, 0);
    for (int p = 0; p < E1_PAGES; p++) {
        e1_page_t *pg = &s->page[p];
        n += sanitize_text(pg->title, E1_LABEL_LEN);
        n += clamp8(&pg->channel, 1, 16, 1);
        n += clamp8(&pg->ports, 0, E1_PORT_ALL, E1_PORT_USB);
        n += clamp8(&pg->rnd_amt, 1, E1_RND_AMT_MAX, E1_RND_AMT_DEFAULT);
        n += clamp8(&pg->rnd_glide, 0, E1_RND_GLIDE_MAX, 0);
        n += clamp8(&pg->anc_ramp, 0, E1_RAMP_MAX, 0);
    }
    for (int c = 0; c < E1_CONTROLS; c++) {
        e1_control_t *k = &s->ctl[c];
        n += sanitize_text(k->label, E1_LABEL_LEN);
        n += sanitize_text(k->label2, E1_LABEL_LEN);
        n += sanitize_text(k->abbr, E1_ABBR_LEN);
        n += sanitize_text(k->abbr2, E1_ABBR_LEN);
        n += clamp8(&k->push, 0, E1_PUSH_COUNT - 1, E1_PUSH_NONE);
        n += clamp8(&k->accel, 0, E1_ACC_COUNT - 1, E1_ACC_SCENE);
        n += clamp8(&k->flags, 0, E1_CF_NO_RANDOM | E1_CF_NO_SNAP, 0);
        n += clamp8(&k->special, 0, E1_SP_COUNT - 1, E1_SP_NONE);
        n += clamp8(&k->push_cc, 0, 127, 0);
        n += clamp8(&k->dest[0].ramp, 0, E1_RAMP_MAX + 1u, E1_RAMP_PAGE);
        n += clamp8(&k->dest[1].ramp, 0, 0, 0);
        if (E1_ROUTE_CH(k->push_route) > 16) {
            k->push_route = E1_ROUTE(0, E1_ROUTE_PORTS(k->push_route));
            n++;
        }
        if (k->special != E1_SP_NONE &&
            (k->push == E1_PUSH_SWAP || k->push == E1_PUSH_NEXT || E1_PUSH_IS_CC(k->push))) {
            /* one position: the morph or amount; the push is the special's */
            k->push = E1_PUSH_NONE;
            n++;
        }
        for (int d = 0; d < E1_DESTS; d++) {
            e1_dest_t *x = &k->dest[d];
            n += clamp8(&x->type, 0, E1_T_COUNT - 1, E1_T_OFF);
            n += clamp8(&x->channel, 0, 16, 0);
            n += clamp8(&x->ports, 0, E1_PORT_ALL, 0);
            n += clamp8(&x->number, 0, 127, 0);
            n += clamp8(&x->number2, 0, 127, 0);
            n += clamp8(&x->display, 0, E1_DISP_COUNT - 1, E1_DISP_127);
            uint16_t top = e1_type_max(x->type);
            n += clamp16(&x->min, top);
            n += clamp16(&x->max, top);
            n += clamp16(&x->anchor, top);
            n += clamp8(&x->dflags, 0, E1_DF_BIPOLAR, 0);
            n += clamp8(&x->disp_dec, 0, 3, 0);
            n += sanitize_text(x->unit, E1_UNIT_LEN);
        }
    }
    return n;
}

static void put_label(char *dst, const char *src)
{
    int i = 0;
    for (; i < E1_LABEL_LEN && src[i]; i++)
        dst[i] = src[i];
    for (; i < E1_LABEL_LEN; i++)
        dst[i] = 0;
}

void e1_scene_default(e1_scene_t *s)
{
    uint8_t *b = (uint8_t *)s;
    for (unsigned i = 0; i < sizeof *s; i++)
        b[i] = 0;
    put_label(s->title, "default");
    s->accel = E1_ACC_ACC0;
    s->tx_page = 1;
    s->bcast_ports = E1_PORT_ALL;
    s->led_level = E1_LED_DEFAULT;
    s->bg_level = E1_BG_DEFAULT;
    s->loop_len = E1_LOOP_LEN_DEFAULT;
    s->loop_stime = E1_STIME_DEFAULT;
    s->bpm_x10 = E1_BPM_DEFAULT;
    s->ssaver = E1_SSAVER_DEFAULT;
    for (int p = 0; p < E1_PAGES; p++) {
        s->page[p].rnd_amt = E1_RND_AMT_DEFAULT;
        char t[4] = {'P', (char)(p >= 9 ? '1' : '0' + p + 1), (char)(p >= 9 ? '0' + p - 9 : 0), 0};
        put_label(s->page[p].title, t);
        s->page[p].channel = (uint8_t)(p + 1);
        s->page[p].ports = E1_PORT_USB;
    }
    for (int c = 0; c < E1_CONTROLS; c++)
        e1_control_default(&s->ctl[c], c % E1_ENCODERS);
}

void e1_control_default(e1_control_t *k, int e)
{
    uint8_t *b = (uint8_t *)k;
    for (unsigned i = 0; i < sizeof *k; i++)
        b[i] = 0;
    char l[6] = {'C', 'C', (char)(e >= 9 ? '1' : '0' + e + 1), (char)(e >= 9 ? '0' + e - 9 : 0), 0, 0};
    put_label(k->label, l);
    k->accel = E1_ACC_SCENE;
    k->rgb[0] = 0;
    k->rgb[1] = 160;
    k->rgb[2] = 255;
    k->dest[0].type = E1_T_CC7;
    k->dest[0].number = (uint8_t)(e + 1);
    k->dest[0].max = 127;
    k->dest[1].type = E1_T_OFF;
    k->dest[1].max = 127;
}
