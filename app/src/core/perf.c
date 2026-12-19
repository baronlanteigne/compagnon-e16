/* Compagnon core: snapshot morph, Random, the preset image (perf.h has the contract). */
#include "perf.h"

#define PS E1_PAGE_SLOTS

static void zero(void *p, uint32_t n)
{
    uint8_t *b = p;
    while (n--)
        *b++ = 0;
}

static int is_swap(const e1_scene_t *s, int c)
{
    return s->ctl[c].push == E1_PUSH_SWAP;
}

int e1_perf_special(const e1_scene_t *s, int page, int kind)
{
    uint8_t want = kind == E1_KIND_SNAP ? E1_SP_SNAP : E1_SP_RAND;
    if (page < 0 || page >= E1_PAGES)
        return -1;
    for (int e = 0; e < E1_ENCODERS; e++)
        if (s->ctl[page * E1_ENCODERS + e].special == want)
            return page * E1_ENCODERS + e;
    return -1;
}

static uint8_t flag_of(int kind)
{
    return kind == E1_KIND_SNAP ? E1_CF_NO_SNAP : E1_CF_NO_RANDOM;
}

int e1_perf_member(const e1_scene_t *s, int c, int kind)
{
    const e1_control_t *k = &s->ctl[c];
    if (k->special != E1_SP_NONE || (k->flags & flag_of(kind)))
        return 0;
    return e1_dest_active(s, c, 0) || e1_dest_active(s, c, 1);
}

/* A special knob's position: both slots, unsent (it sends nothing). */
static uint32_t put_special(e1_perf_t *P, int c, uint16_t pos)
{
    if (c < 0 || (P->ctl->pos[c * 2] == pos && P->ctl->pos[c * 2 + 1] == pos))
        return 0;
    P->ctl->pos[c * 2] = P->ctl->pos[c * 2 + 1] = pos;
    return E1_EV_VALUES;
}

uint16_t e1_rand_amount_pos(int pct)
{
    if (pct < 1)
        pct = 1;
    if (pct > (int)E1_RND_AMT_MAX)
        pct = (int)E1_RND_AMT_MAX;
    return (uint16_t)(((uint32_t)(pct - 1) * E1_VMAX + (E1_RND_AMT_MAX - 1u) / 2u) / (E1_RND_AMT_MAX - 1u));
}

static int amount_of_pos(uint16_t pos)
{
    return 1 + (int)(((uint32_t)pos * (E1_RND_AMT_MAX - 1u) + E1_VMAX / 2u) / E1_VMAX);
}

/* ---- anchor ramps ---- */

static void ramp_drop(e1_perf_t *P, int c)
{
    for (int i = 0; i < E1_RAMPS; i++)
        if ((P->r_mask >> i & 1u) && P->ramp[i].ctl == c)
            P->r_mask &= (uint8_t)~(1u << i);
}

int e1_anchor_ramping(const e1_perf_t *P, int c)
{
    for (int i = 0; i < E1_RAMPS; i++)
        if ((P->r_mask >> i & 1u) && P->ramp[i].ctl == c)
            return 1;
    return 0;
}

int e1_anchor_ramp(e1_perf_t *P, int c)
{
    const e1_scene_t *s = P->ctl->scene;
    if (c < 0 || c >= E1_CONTROLS || s->ctl[c].push != E1_PUSH_ANCHOR)
        return 0;
    const e1_dest_t *x = &s->ctl[c].dest[0];
    uint32_t ms = E1_KNOB_RAMP(s, c);
    uint16_t from = P->ctl->pos[c * 2], to = e1_out_to_pos(x, x->anchor);
    e1_perf_touched(P, c, 0); /* out of Random's glide, and of a ramp under way */
    if (!ms || from == to)
        return 0;
    int at = 0;
    for (int i = 0; i < E1_RAMPS; i++) { /* a free one, else the oldest */
        if (!(P->r_mask >> i & 1u)) {
            at = i;
            break;
        }
        if (P->now_ms - P->ramp[i].t0 > P->now_ms - P->ramp[at].t0)
            at = i;
    }
    e1_ramp_t *r = &P->ramp[at];
    if (P->r_mask >> at & 1u) /* the oldest, bumped: it lands on its anchor now */
        e1_ctl_set_pos(P->ctl, r->ctl, 0, r->to);
    r->ctl = (uint16_t)c;
    r->from = from;
    r->to = to;
    r->ms = (uint16_t)ms;
    r->t0 = P->now_ms;
    P->r_mask |= (uint8_t)(1u << at);
    return 1;
}

static uint32_t ramp_step(e1_perf_t *P)
{
    uint32_t ev = 0;
    for (int i = 0; i < E1_RAMPS; i++) {
        if (!(P->r_mask >> i & 1u))
            continue;
        const e1_ramp_t *r = &P->ramp[i];
        uint32_t el = P->now_ms - r->t0;
        int32_t a = r->from, b = r->to;
        int32_t v = el >= r->ms ? b : a + (int32_t)((int64_t)(b - a) * el / r->ms);
        ev |= e1_ctl_set_pos(P->ctl, r->ctl, 0, (uint16_t)v);
        if (el >= r->ms)
            P->r_mask &= (uint8_t)~(1u << i);
    }
    return ev;
}

void e1_perf_remap(e1_perf_t *P)
{
    const e1_scene_t *s = P->ctl->scene;
    P->g_page = -1;
    P->g_mask = 0;
    P->r_mask = 0;
    P->way.page = -1;
    for (int pg = 0; pg < E1_PAGES; pg++) {
        int k = e1_perf_special(s, pg, E1_KIND_SNAP);
        if (k >= 0) /* a new Snapshot knob takes the page's morph position */
            put_special(P, k, P->morph[pg]);
        P->applied[pg] = P->morph[pg];
        put_special(P, e1_perf_special(s, pg, E1_KIND_RAND), e1_rand_amount_pos(s->page[pg].rnd_amt));
    }
}

void e1_perf_init(e1_perf_t *P, e1_ctl_t *ctl, uint32_t seed, uint32_t now_ms)
{
    zero(P, sizeof *P);
    P->ctl = ctl;
    P->rng = seed ? seed : 0x9E3779B9u;
    P->now_ms = now_ms;
    e1_perf_remap(P);
}

/* ---- snapshots ---- */

#define ECHO_MS 250u /* a host that sends CCs back is at most this late */

/* a + (b - a) * n / of, rounded (0 <= n <= of <= E1_VMAX). */
static uint16_t part(int32_t a, int32_t b, int32_t n, int32_t of)
{
    int32_t num = (b - a) * n;
    return (uint16_t)(a + (num + (num >= 0 ? of / 2 : -(of / 2))) / of);
}

/* 1 if position p sends a value from p0's to p1's: on every active dest of
 * the slot (all), or on one of them. */
static int sends_within(const e1_scene_t *s, int slot, uint16_t p, uint16_t p0, uint16_t p1, int all)
{
    int c = slot >> 1, first = 0, last = 1;
    if (is_swap(s, c))
        first = last = slot & 1;
    for (int d = first; d <= last; d++) {
        if (!e1_dest_active(s, c, d))
            continue;
        const e1_dest_t *x = &s->ctl[c].dest[d];
        uint16_t v = e1_pos_to_out(x, e1_ctl_snap(s, c, p)), v0 = e1_pos_to_out(x, e1_ctl_snap(s, c, p0)),
                 v1 = e1_pos_to_out(x, e1_ctl_snap(s, c, p1));
        if ((v0 <= v1 ? v >= v0 && v <= v1 : v >= v1 && v <= v0) != all)
            return !all;
    }
    return all;
}

/* Where page slot i is for the morph. A host sending our CCs back puts it
 * on an output value's position, and late ones where it was a moment ago:
 * that isn't a move, it's still where the last step left it. */
static uint16_t way_at(const e1_perf_t *P, int slot, int i)
{
    const e1_way_t *w = &P->way;
    uint16_t p = P->ctl->pos[slot], q = w->seen[i];
    if (w->page != slot / PS || e1_bit(P->ctl->moved, slot))
        return p;
    if (sends_within(P->ctl->scene, slot, p, q, q, 0) ||
        (P->now_ms - w->ms < ECHO_MS && sends_within(P->ctl->scene, slot, p, w->from[i], q, 0)))
        return q;
    return p;
}

/* Page pg's morph went from m0 to P->morph[pg]. */
static uint32_t morph_apply(e1_perf_t *P, int pg, uint16_t m0)
{
    const e1_scene_t *s = P->ctl->scene;
    e1_way_t *w = &P->way;
    const uint16_t *a = &P->snaps.ab[0][pg * PS], *b = &P->snaps.ab[1][pg * PS];
    int32_t m = P->morph[pg];
    int up = m > m0, start = w->page != pg || w->up != up;
    uint16_t at[PS];
    uint32_t in = 0, ev = 0; /* in: the members' page slots */
    for (int i = 0; i < PS; i++) {
        int c = pg * E1_ENCODERS + (i >> 1);
        if (!e1_perf_member(s, c, E1_KIND_SNAP) || ((i & 1) && !is_swap(s, c)))
            continue;
        in |= 1u << i;
        ramp_drop(P, c);
        at[i] = way_at(P, pg * PS + i, i);
        start |= at[i] != w->seen[i];
    }
    if (start) {
        w->page = (int8_t)pg;
        w->up = (uint8_t)up;
        w->m = m0;
        w->off = 0;
        for (int i = 0; i < PS; i++) {
            if (!(in >> i & 1u))
                continue;
            int slot = pg * PS + i;
            uint16_t l = part(a[i], b[i], m0, (int32_t)E1_VMAX);
            w->from[i] = at[i];
            /* less than one output value off it, sends nothing new: on it */
            if (at[i] != l && (e1_bit(P->ctl->moved, slot) || !sends_within(s, slot, at[i], l, l, 1)))
                w->off |= 1u << i;
        }
    }
    for (int i = 0; i < PS; i++) {
        if (!(in >> i & 1u))
            continue;
        uint16_t v = !(w->off >> i & 1u) ? part(a[i], b[i], m, (int32_t)E1_VMAX)
                     : up                ? part(w->from[i], b[i], m - w->m, (int32_t)E1_VMAX - w->m)
                                         : part(w->from[i], a[i], w->m - m, w->m);
        ev |= e1_ctl_set_pos(P->ctl, pg * E1_ENCODERS + (i >> 1), i & 1, v);
    }
    for (int i = 0; i < PS; i++) { /* after all of them: linked knobs move each other */
        if (!(in >> i & 1u))
            continue;
        w->seen[i] = P->ctl->pos[pg * PS + i];
        e1_bit_clr(P->ctl->moved, pg * PS + i);
    }
    w->ms = P->now_ms;
    return ev;
}

uint32_t e1_snap_store(e1_perf_t *P, int page, int which)
{
    if (page < 0 || page >= E1_PAGES)
        return 0;
    which &= 1;
    for (int i = 0; i < PS; i++) /* every slot of the page: members added later have theirs too */
        P->snaps.ab[which][page * PS + i] = P->ctl->pos[page * PS + i];
    P->snaps.set[page] |= which ? E1_SNAP_B : E1_SNAP_A;
    P->snaps_dirty = 1;
    P->way.page = -1;
    uint16_t m = which ? (uint16_t)E1_VMAX : 0; /* at that end: nothing moves */
    P->morph[page] = P->applied[page] = m;
    return put_special(P, e1_perf_special(P->ctl->scene, page, E1_KIND_SNAP), m) | E1_EV_VALUES;
}

void e1_snap_from(e1_perf_t *P, int page, int which, const uint16_t *pos)
{
    if (page < 0 || page >= E1_PAGES)
        return;
    which &= 1;
    for (int i = 0; i < PS; i++)
        P->snaps.ab[which][page * PS + i] = pos[page * PS + i];
    P->snaps.set[page] |= which ? E1_SNAP_B : E1_SNAP_A;
    P->snaps_dirty = 1;
    P->way.page = -1;
}

uint16_t e1_snap_pos(const e1_perf_t *P, int page)
{
    int k = e1_perf_special(P->ctl->scene, page, E1_KIND_SNAP);
    return k >= 0 ? P->ctl->pos[k * 2] : P->morph[page];
}

uint32_t e1_snap_morph(e1_perf_t *P, int page, uint16_t pos)
{
    if (page < 0 || page >= E1_PAGES)
        return 0;
    if (pos > E1_VMAX)
        pos = E1_VMAX;
    P->morph[page] = pos;
    return put_special(P, e1_perf_special(P->ctl->scene, page, E1_KIND_SNAP), pos);
}

uint32_t e1_snap_nudge(e1_perf_t *P, int page, int steps)
{
    int32_t v = (int32_t)e1_snap_pos(P, page) + steps * (int32_t)((E1_VMAX + 1u) / 128u);
    if (v < 0)
        v = 0;
    if (v > (int32_t)E1_VMAX)
        v = (int32_t)E1_VMAX;
    return e1_snap_morph(P, page, (uint16_t)v);
}

/* ---- Random ---- */

static uint32_t rnd(e1_perf_t *P)
{
    uint32_t x = P->rng; /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return P->rng = x;
}

static uint16_t rand_target(e1_perf_t *P, uint16_t from, int pct)
{
    int32_t spread = (int32_t)((uint32_t)pct * E1_VMAX / (2u * 100u));
    int32_t off = (int32_t)(rnd(P) % (uint32_t)(2 * spread + 1)) - spread;
    int32_t v = (int32_t)from + off;
    if (v < 0)
        v = -v; /* folded back from the end */
    if (v > (int32_t)E1_VMAX)
        v = 2 * (int32_t)E1_VMAX - v;
    if (v < 0)
        v = 0;
    if (v > (int32_t)E1_VMAX)
        v = (int32_t)E1_VMAX;
    return (uint16_t)v;
}

/* Every knob still gliding goes to its target. */
static uint32_t glide_step(e1_perf_t *P, int finish)
{
    if (P->g_page < 0)
        return 0;
    uint32_t el = P->now_ms - P->g_t0, ev = 0;
    int done = finish || el >= P->g_ms;
    for (int i = 0; i < PS; i++) {
        if (!(P->g_mask >> i & 1u))
            continue;
        int slot = P->g_page * PS + i;
        int32_t a = P->g_from[i], b = P->g_to[i];
        int32_t v = done ? b : a + (int32_t)((int64_t)(b - a) * el / P->g_ms);
        ev |= e1_ctl_set_pos(P->ctl, slot >> 1, slot & 1, (uint16_t)v);
    }
    if (done) {
        P->g_page = -1;
        P->g_mask = 0;
    }
    return ev;
}

uint32_t e1_rand_fire(e1_perf_t *P, int page)
{
    if (page < 0 || page >= E1_PAGES)
        return 0;
    uint32_t ev = glide_step(P, 1);
    const e1_scene_t *s = P->ctl->scene;
    int pct = s->page[page].rnd_amt;
    uint32_t glide = (uint32_t)s->page[page].rnd_glide * 100u;
    uint32_t mask = 0;
    for (int e = 0; e < E1_ENCODERS; e++) {
        int c = page * E1_ENCODERS + e;
        if (!e1_perf_member(s, c, E1_KIND_RAND))
            continue;
        ramp_drop(P, c);
        for (int d = 0; d <= is_swap(s, c); d++) {
            int i = e * 2 + d;
            uint16_t from = P->ctl->pos[c * 2 + d], to = rand_target(P, from, pct);
            if (!glide) {
                ev |= e1_ctl_set_pos(P->ctl, c, d, to);
                continue;
            }
            P->g_from[i] = from;
            P->g_to[i] = to;
            mask |= 1u << i;
        }
    }
    if (mask) {
        P->g_page = (int8_t)page;
        P->g_mask = mask;
        P->g_t0 = P->now_ms;
        P->g_ms = glide;
    }
    return ev;
}

void e1_rand_amount(e1_perf_t *P, int page, int pct)
{
    if (page < 0 || page >= E1_PAGES)
        return;
    if (pct < 1)
        pct = 1;
    if (pct > (int)E1_RND_AMT_MAX)
        pct = (int)E1_RND_AMT_MAX;
    e1_page_t *pg = &P->ctl->scene->page[page];
    if (pg->rnd_amt != pct) {
        pg->rnd_amt = (uint8_t)pct;
        P->edited = 1;
    }
    put_special(P, e1_perf_special(P->ctl->scene, page, E1_KIND_RAND), e1_rand_amount_pos(pct));
}

void e1_rand_glide(e1_perf_t *P, int page, int tenths)
{
    if (page < 0 || page >= E1_PAGES)
        return;
    if (tenths < 0)
        tenths = 0;
    if (tenths > (int)E1_RND_GLIDE_MAX)
        tenths = (int)E1_RND_GLIDE_MAX;
    e1_page_t *pg = &P->ctl->scene->page[page];
    if (pg->rnd_glide != tenths) {
        pg->rnd_glide = (uint8_t)tenths;
        P->edited = 1;
    }
}

void e1_perf_touched(e1_perf_t *P, int ctl, int d)
{
    ramp_drop(P, ctl);
    if (P->g_page < 0 || ctl / E1_ENCODERS != P->g_page)
        return;
    int i = (ctl % E1_ENCODERS) * 2 + (is_swap(P->ctl->scene, ctl) ? (d & 1) : 0);
    P->g_mask &= ~(1u << i);
}

/* ---- members ---- */

void e1_perf_toggle(e1_perf_t *P, int ctl, int kind)
{
    if (ctl < 0 || ctl >= E1_CONTROLS || P->ctl->scene->ctl[ctl].special != E1_SP_NONE)
        return;
    P->ctl->scene->ctl[ctl].flags ^= flag_of(kind);
    P->edited = 1;
    P->way.page = -1;
}

void e1_perf_toggle_page(e1_perf_t *P, int page, int kind)
{
    e1_scene_t *s = P->ctl->scene;
    int all = 1;
    for (int e = 0; e < E1_ENCODERS; e++) {
        const e1_control_t *k = &s->ctl[page * E1_ENCODERS + e];
        if (k->special == E1_SP_NONE && (k->flags & flag_of(kind)))
            all = 0;
    }
    for (int e = 0; e < E1_ENCODERS; e++) {
        e1_control_t *k = &s->ctl[page * E1_ENCODERS + e];
        if (k->special != E1_SP_NONE)
            continue;
        if (all)
            k->flags |= flag_of(kind);
        else
            k->flags &= (uint8_t)~flag_of(kind);
    }
    P->edited = 1;
    P->way.page = -1;
}

/* ---- the pass ---- */

uint32_t e1_perf_service(e1_perf_t *P, uint32_t now_ms)
{
    P->now_ms = now_ms;
    e1_scene_t *s = P->ctl->scene;
    uint32_t ev = 0;
    for (int pg = 0; pg < E1_PAGES; pg++) {
        int k = e1_perf_special(s, pg, E1_KIND_SNAP);
        if (k >= 0)
            P->morph[pg] = P->ctl->pos[k * 2];
        if (P->morph[pg] != P->applied[pg]) {
            uint16_t m0 = P->applied[pg];
            P->applied[pg] = P->morph[pg];
            if ((P->snaps.set[pg] & (E1_SNAP_A | E1_SNAP_B)) == (E1_SNAP_A | E1_SNAP_B))
                ev |= morph_apply(P, pg, m0);
        }
        int r = e1_perf_special(s, pg, E1_KIND_RAND);
        if (r >= 0) {
            int pct = amount_of_pos(P->ctl->pos[r * 2]);
            if (pct != s->page[pg].rnd_amt) {
                s->page[pg].rnd_amt = (uint8_t)pct;
                P->edited = 1;
            }
        }
    }
    return ev | glide_step(P, 0) | ramp_step(P);
}

/* ---- presets ---- */

void e1_preset_capture(const e1_ctl_t *c, uint16_t *pos)
{
    for (int i = 0; i < E1_SLOTS; i++)
        pos[i] = c->pos[i];
}

uint32_t e1_preset_apply(e1_perf_t *P, const uint16_t *pos, int transmit)
{
    const e1_scene_t *s = P->ctl->scene;
    uint32_t ev = 0;
    P->g_page = -1; /* a glide or ramp under way stops where it is */
    P->g_mask = 0;
    P->r_mask = 0;
    for (int c = 0; c < E1_CONTROLS; c++) {
        if (s->ctl[c].special != E1_SP_NONE)
            continue; /* morph position and amount stay */
        for (int d = 0; d <= is_swap(s, c); d++) {
            uint16_t v = pos[c * 2 + d];
            ev |= e1_ctl_set_pos(P->ctl, c, d, v > E1_VMAX ? (uint16_t)E1_VMAX : v);
        }
    }
    if (transmit)
        e1_ctl_transmit_all(P->ctl);
    return ev | E1_EV_VALUES;
}

void e1_preset_seal(e1_presetfile_t *f)
{
    e1_file_seal_as(f->hdr, "E1PR", E1_PRESET_FMT, 0, (uint32_t)E1_PRESET_PAYLOAD);
}

int e1_preset_check(const e1_presetfile_t *f, int len)
{
    uint32_t seq, fmt;
    return len == (int)sizeof *f && e1_file_check_as(f->hdr, (uint32_t)len, "E1PR", &seq, &fmt) == E1_STORE_OK &&
           fmt == E1_PRESET_FMT;
}

void e1_snaps_seal(e1_perf_t *P)
{
    e1_file_seal_as(P->snaps.hdr, "E1SN", E1_SNAP_FMT, 0, (uint32_t)E1_SNAP_PAYLOAD);
}

int e1_snaps_check(e1_perf_t *P, int len)
{
    uint32_t seq, fmt;
    P->way.page = -1;
    int ok = (len == (int)sizeof P->snaps || len == (int)E1_SNAP_V1_SIZE) &&
             e1_file_check_as(P->snaps.hdr, (uint32_t)len, "E1SN", &seq, &fmt) == E1_STORE_OK &&
             fmt == (len == (int)sizeof P->snaps ? E1_SNAP_FMT : 1u);
    if (!ok) {
        zero(&P->snaps, sizeof P->snaps);
        return 0;
    }
    if (fmt == 1u)
        zero(P->snaps.names, sizeof P->snaps.names);
    for (int p = 0; p < E1_PRESETS; p++) { /* a name ends at its first non-ASCII byte */
        char *nm = P->snaps.names[p];
        int end = 0;
        while (end < E1_PNAME_LEN && nm[end] >= 32 && nm[end] <= 126)
            end++;
        for (int i = end; i < E1_PNAME_LEN; i++)
            nm[i] = 0;
    }
    return 1;
}

void e1_preset_name_set(e1_perf_t *P, int slot, const uint8_t *s, int n)
{
    if (slot < 0 || slot >= E1_PRESETS)
        return;
    char *nm = P->snaps.names[slot];
    for (int i = 0; i < E1_PNAME_LEN; i++) {
        char ch = i < n && s[i] >= 32 && s[i] <= 126 ? (char)s[i] : 0;
        if (nm[i] != ch)
            P->snaps_dirty = 1;
        nm[i] = ch;
        if (!ch)
            n = i; /* the rest: NUL */
    }
}
