/* Compagnon core: the looper (loop.h has the contract). */
#include "loop.h"

#define BLK E1_LOOP_BLOCK
#define NB E1_LOOP_NO_BLOCK

static void zero(void *p, uint32_t n)
{
    uint8_t *b = p;
    while (n--)
        *b++ = 0;
}

static uint32_t ceil_to(uint32_t v, uint32_t q)
{
    return (v + q - 1u) / q * q;
}

/* ---- the pool ---- */

#define OWN E1_LOOP_BLOCKS

uint16_t *e1_loop_block(e1_looper_t *L, uint16_t b)
{
    return b < OWN ? L->pool[b] : L->extra[b - OWN];
}

static void free_from(e1_looper_t *L, uint16_t b)
{
    while (b != NB) {
        uint16_t nx = L->next[b];
        if (b < OWN) {
            L->next[b] = L->free_head;
            L->free_head = b;
        } else {
            L->next[b] = L->xfree_head;
            L->xfree_head = b;
            L->xfree++;
        }
        L->free_blocks++;
        b = nx;
    }
}

static void track_free(e1_looper_t *L, e1_track_t *t)
{
    free_from(L, t->head);
    zero(t, sizeof *t);
    t->head = t->tail = t->cache_blk = NB;
}

static int alloc_block(e1_looper_t *L, e1_track_t *t)
{
    uint16_t b = L->free_head;
    if (b != NB) {
        L->free_head = L->next[b];
    } else { /* the own blocks first, then the lent ones */
        b = L->xfree_head;
        if (b == NB)
            return 0;
        L->xfree_head = L->next[b];
        L->xfree--;
    }
    L->free_blocks--;
    L->next[b] = NB;
    if (t->head == NB)
        t->head = b;
    else
        L->next[t->tail] = b;
    t->tail = b;
    t->nblk++;
    return 1;
}

/* The chain holds at least `samples` samples. */
static int ensure(e1_looper_t *L, e1_track_t *t, uint32_t samples)
{
    while ((uint32_t)t->nblk * BLK < samples)
        if (!alloc_block(L, t))
            return 0;
    return 1;
}

/* Sample j of the chain (skip counted in); the chain must hold it. */
static uint16_t *at(e1_looper_t *L, e1_track_t *t, uint32_t j)
{
    static uint16_t nowhere;
    uint32_t b = j / BLK, bi = 0;
    uint16_t blk = t->head;
    if (b >= t->nblk)
        return &nowhere;
    if (t->cache_blk != NB && t->cache_bi <= b) {
        blk = t->cache_blk;
        bi = t->cache_bi;
    }
    while (bi < b) {
        blk = L->next[blk];
        bi++;
    }
    t->cache_blk = blk;
    t->cache_bi = (uint16_t)bi;
    return &e1_loop_block(L, blk)[j % BLK];
}

/* Frees the blocks before skip and after skip + n. */
static void trim(e1_looper_t *L, e1_track_t *t)
{
    while (t->skip >= BLK && t->nblk > 1) {
        uint16_t h = t->head;
        t->head = L->next[h];
        L->next[h] = NB;
        free_from(L, h);
        t->nblk--;
        t->skip = (uint16_t)(t->skip - BLK);
    }
    uint32_t keep = ((uint32_t)t->skip + t->n + BLK - 1u) / BLK;
    if (keep >= 1u && keep < t->nblk) {
        uint16_t b = t->head;
        for (uint32_t i = 1; i < keep; i++)
            b = L->next[b];
        free_from(L, L->next[b]);
        L->next[b] = NB;
        t->tail = b;
        t->nblk = (uint16_t)keep;
    }
    t->cache_blk = NB;
}

/* Sample k of the loop, in phase order (0..n-1). */
static uint16_t loop_sample(e1_looper_t *L, e1_track_t *t, uint32_t k)
{
    return *at(L, t, t->skip + (k + t->ofs) % t->n);
}

/* ---- tracks ---- */

static int slot_of(const e1_looper_t *L, int ctl, int d)
{
    return ctl * 2 + (L->ctl->scene->ctl[ctl].push == E1_PUSH_SWAP ? (d & 1) : 0);
}

static e1_track_t *find(e1_looper_t *L, int slot)
{
    for (int i = 0; i < E1_LOOP_TRACKS; i++)
        if (L->t[i].state != E1_TR_FREE && L->t[i].slot == slot)
            return &L->t[i];
    return 0;
}

const e1_track_t *e1_loop_track(const e1_looper_t *L, int slot)
{
    for (int i = 0; i < E1_LOOP_TRACKS; i++)
        if (L->t[i].state != E1_TR_FREE && L->t[i].slot == slot)
            return &L->t[i];
    return 0;
}

static uint16_t bpm_now(const e1_looper_t *L)
{
    return L->clk->bpm_x10 ? L->clk->bpm_x10 : (uint16_t)E1_BPM_DEFAULT;
}

static void rec_upto(e1_looper_t *L, e1_track_t *t, uint32_t i);

static void start_rec(e1_looper_t *L, int slot)
{
    e1_track_t *t = find(L, slot);
    if (t)
        track_free(L, t); /* a new recording replaces the loop */
    for (int i = 0; i < E1_LOOP_TRACKS && !t; i++)
        if (L->t[i].state == E1_TR_FREE)
            t = &L->t[i];
    if (!t) {
        L->ev |= E1_LEV_TRACKS;
        return;
    }
    const e1_scene_t *s = L->ctl->scene;
    zero(t, sizeof *t);
    t->head = t->tail = t->cache_blk = NB;
    t->slot = (uint16_t)slot;
    t->mode = s->loop_mode;
    t->smode = s->loop_smode;
    t->stime = s->loop_stime;
    t->odub = s->loop_odub;
    t->held = L->ctl->pos[slot];
    t->touch_ms = L->now_ms;
    t->jumps = L->clk->jumps;
    if (t->mode == E1_LM_NOSYNC) {
        t->step = E1_LOOP_STEP_MS;
        t->t0 = L->now_ms;
        t->maxn = (uint16_t)(E1_LOOP_MAX_MS / E1_LOOP_STEP_MS);
        t->state = E1_TR_REC;
        rec_upto(L, t, 0); /* sample 0: the knob as the recording starts */
        return;
    }
    uint16_t bpm = bpm_now(L);
    uint32_t pos = L->clk->pos;
    t->step = e1_clock_step_for(bpm, E1_LOOP_RATE_HZ);
    uint32_t max60 = e1_clock_ms_to_clocks(E1_LOOP_MAX_MS, bpm) / t->step;
    if (t->mode == E1_LM_FREE) {
        t->q = s->loop_quant == E1_LQ_BEAT ? E1_PPQN : E1_BAR;
        t->t0 = pos - pos % t->step;
        t->start = ceil_to(pos, t->q);
        uint32_t m = max60 + t->q / t->step; /* the pre-roll on top */
        t->maxn = (uint16_t)(m > 65535u ? 65535u : m);
        t->state = E1_TR_REC;
        rec_upto(L, t, (pos - t->t0) / t->step);
        return;
    }
    /* Fixed: the whole length now, or nothing */
    t->q = s->loop_quant == E1_LQ_PHRASE ? 4u * E1_BAR : E1_BAR;
    t->len = (uint32_t)(s->loop_len ? s->loop_len : E1_LOOP_LEN_DEFAULT) * E1_PPQN;
    uint32_t n = t->len / t->step;
    if (n > max60) {
        L->ev |= E1_LEV_LONG;
        track_free(L, t);
        return;
    }
    if (!ensure(L, t, n)) {
        L->ev |= E1_LEV_FULL;
        track_free(L, t);
        return;
    }
    t->maxn = (uint16_t)n;
    t->start = ceil_to(pos, t->q);
    t->state = E1_TR_COUNTIN;
}

/* Free Sync's end: the loop window from start, rounded to quanta, the
 * pre-roll moved to the end. 0 if it couldn't be kept (pool full). */
static int finish_free(e1_looper_t *L, e1_track_t *t)
{
    uint32_t pre = (t->start - t->t0) / t->step;
    if (t->n < pre) { /* stopped before the loop began: the gap holds the last value */
        if (!ensure(L, t, pre))
            return 0;
        while (t->n < pre)
            *at(L, t, t->n++) = t->held;
    }
    uint32_t w = t->n, a = w - pre;
    uint32_t end = t->t0 + w * t->step;
    int32_t d = (int32_t)(end - t->start);
    uint32_t lq = d > 0 ? ((uint32_t)d + t->q / 2u) / t->q : 0u;
    if (lq < 1u)
        lq = 1u;
    for (;; lq--) {
        uint32_t n = lq * t->q / t->step;
        if (n <= 65535u) {
            if (a >= n) { /* trimmed: the window is all recorded */
                t->skip = (uint16_t)pre;
                t->ofs = 0;
                t->n = (uint16_t)n;
                return 1;
            }
            uint32_t p2 = pre < n - a ? pre : n - a; /* pre-roll that fits, its tail */
            uint32_t f = n - a - p2;                 /* held between the two */
            if (ensure(L, t, w + f)) {
                for (uint32_t k = 0; k < f; k++)
                    *at(L, t, w + k) = t->held;
                t->skip = (uint16_t)(pre - p2);
                t->ofs = (uint16_t)p2;
                t->n = (uint16_t)n;
                return 1;
            }
        }
        if (lq == 1u)
            return 0;
    }
}

/* Ends a recording (a count-in is dropped): it becomes a loop. */
static void finish(e1_looper_t *L, e1_track_t *t)
{
    if (t->state == E1_TR_COUNTIN) {
        track_free(L, t);
        return;
    }
    if (t->state != E1_TR_REC)
        return;
    if (t->mode == E1_LM_NOSYNC) {
        if (t->n == 0) {
            if (!ensure(L, t, 1)) {
                L->ev |= E1_LEV_FULL;
                track_free(L, t);
                return;
            }
            *at(L, t, 0) = t->held;
            t->n = 1;
        }
        t->skip = 0;
        t->ofs = 0;
        t->phase = 0;
    } else if (t->mode == E1_LM_FREE) {
        if (!finish_free(L, t)) {
            L->ev |= E1_LEV_FULL;
            track_free(L, t);
            return;
        }
    } else {
        while (t->n < t->maxn) /* stopped early: the rest holds (blocks taken at the start) */
            *at(L, t, t->n++) = t->held;
        t->n = t->maxn;
        t->skip = 0;
        t->ofs = 0;
    }
    t->len = (uint32_t)t->n * t->step;
    trim(L, t);
    t->first = loop_sample(L, t, 0);
    t->last = loop_sample(L, t, t->n - 1u);
    t->filled = 0;
    t->hold_off = L->now_ms - t->touch_ms < E1_LOOP_TOUCH_MS;
    t->state = E1_TR_LOOP;
}

/* ---- playback ---- */

static uint32_t phase_of(const e1_looper_t *L, const e1_track_t *t)
{
    if (t->mode == E1_LM_NOSYNC)
        return t->phase;
    int32_t d = (int32_t)(L->clk->pos - t->start);
    if (d >= 0)
        return (uint32_t)d % t->len;
    return (t->len - (uint32_t)(-(int64_t)d) % t->len) % t->len;
}

static int32_t lerp(int32_t a, int32_t b, int64_t num, int64_t den)
{
    return den > 0 ? a + (int32_t)((int64_t)(b - a) * num / den) : b;
}

static uint16_t value_at(e1_looper_t *L, e1_track_t *t, uint32_t ph)
{
    uint32_t k = ph / t->step, f = ph % t->step;
    int32_t v = loop_sample(L, t, k);
    if (f && k + 1u < t->n)
        v = lerp(v, loop_sample(L, t, k + 1u), f, t->step);
    if (t->stime) {
        uint32_t ms = (uint32_t)t->stime * 10u;
        uint32_t T = t->mode == E1_LM_NOSYNC ? ms : e1_clock_ms_to_clocks(ms, bpm_now(L));
        if (T > t->len / 2u)
            T = t->len / 2u;
        if (T) {
            if (t->smode == E1_SM_TAIL) {
                if (ph >= t->len - T)
                    v = lerp(v, t->first, ph - (t->len - T), T);
            } else {
                uint32_t h = T / 2u ? T / 2u : 1u;
                int32_t mid = ((int32_t)t->first + t->last) / 2;
                if (ph >= t->len - h)
                    v = lerp(v, mid, ph - (t->len - h), h);
                else if (ph < h)
                    v = lerp(mid, v, ph, h);
            }
        }
    }
    if (v < 0)
        v = 0;
    if (v > (int32_t)E1_VMAX)
        v = (int32_t)E1_VMAX;
    return (uint16_t)v;
}

static uint32_t play(e1_looper_t *L, e1_track_t *t)
{
    uint16_t v = value_at(L, t, phase_of(L, t));
    return e1_ctl_set_pos(L->ctl, t->slot >> 1, t->slot & 1, v);
}

/* ---- recording ---- */

/* No Sync / Free: samples up to index i, from the last value to the
 * knob's (a pass that came late fills the gap with a ramp). */
static void rec_upto(e1_looper_t *L, e1_track_t *t, uint32_t i)
{
    if (i < t->n)
        return;
    int32_t from = t->held, to = L->ctl->pos[t->slot];
    uint32_t first = t->n, span = i - first + 1u;
    while (t->n <= i) {
        if (t->n >= t->maxn) {
            L->ev |= E1_LEV_MAXLEN;
            finish(L, t);
            return;
        }
        if (!ensure(L, t, (uint32_t)t->n + 1u)) {
            L->ev |= E1_LEV_FULL;
            finish(L, t);
            return;
        }
        uint16_t v = (uint16_t)lerp(from, to, t->n - first + 1u, span);
        *at(L, t, t->n) = v;
        t->held = v;
        t->n++;
    }
}

/* Fixed: the first pass, then overdub cycles. Returns ctl events. */
static uint32_t rec_fixed(e1_looper_t *L, e1_track_t *t)
{
    int32_t d = (int32_t)(L->clk->pos - t->start);
    if (d < 0)
        return 0;
    uint32_t i = (uint32_t)d / t->step;
    if (!t->filled) {
        int32_t from = t->held, to = L->ctl->pos[t->slot];
        uint32_t first = t->n, last = i < t->maxn ? i : t->maxn - 1u;
        uint32_t span = last >= first ? last - first + 1u : 1u;
        while (t->n <= last) {
            uint16_t v = (uint16_t)lerp(from, to, t->n - first + 1u, span);
            *at(L, t, t->n) = v;
            t->held = v;
            t->n++;
        }
        if (t->n < t->maxn)
            return 0;
        if (!t->odub) {
            finish(L, t);
            return 0;
        }
        t->filled = 1; /* overdub: it loops while still recording */
        t->len = (uint32_t)t->maxn * t->step;
        t->first = *at(L, t, 0);
        t->last = *at(L, t, t->maxn - 1u);
        t->done = t->maxn;
        return 0;
    }
    int touched = L->now_ms - t->touch_ms < E1_LOOP_TOUCH_MS;
    uint16_t v = L->ctl->pos[t->slot];
    for (; t->done <= i; t->done++) {
        if (!touched)
            continue;
        uint32_t k = t->done % t->maxn;
        *at(L, t, k) = v;
        if (k == 0)
            t->first = v;
        if (k == t->maxn - 1u)
            t->last = v;
    }
    return touched || !L->playing ? 0 : play(L, t);
}

/* ---- the API ---- */

void e1_loop_init(e1_looper_t *L, e1_ctl_t *ctl, const e1_clock_t *clk, uint32_t now_ms)
{
    zero(L, sizeof *L);
    L->ctl = ctl;
    L->clk = clk;
    L->playing = 1;
    L->now_ms = now_ms;
    for (int b = 0; b < OWN; b++)
        L->next[b] = (uint16_t)(b + 1 < OWN ? (unsigned)b + 1u : NB);
    L->free_head = 0;
    L->free_blocks = OWN;
    L->xfree_head = NB;
    for (int i = 0; i < E1_LOOP_TRACKS; i++)
        L->t[i].head = L->t[i].tail = L->t[i].cache_blk = NB;
}

void e1_loop_lend(e1_looper_t *L, void *buf, uint32_t bytes)
{
    uintptr_t a = (uintptr_t)buf, al = (a + 1u) & ~(uintptr_t)1u;
    if (L->extra || !buf || bytes < al - a)
        return;
    uint32_t n = (bytes - (uint32_t)(al - a)) / (BLK * 2u);
    if (n > E1_LOOP_XMAX)
        n = E1_LOOP_XMAX;
    if (!n)
        return;
    L->extra = (uint16_t(*)[BLK])al;
    L->nx = (uint16_t)n;
    L->xfree_head = NB;
    L->xfree = 0;
    for (uint32_t i = n; i-- > 0;) {
        uint16_t b = (uint16_t)(OWN + i);
        L->next[b] = L->xfree_head;
        L->xfree_head = b;
        L->xfree++;
    }
    L->free_blocks = (uint16_t)(L->free_blocks + n);
}

int e1_loop_reclaim(e1_looper_t *L)
{
    if (!L->extra)
        return 1;
    uint32_t used = (uint32_t)L->nx - L->xfree, own_free = (uint32_t)L->free_blocks - L->xfree;
    if (used > own_free)
        return 0;
    for (int i = 0; i < E1_LOOP_TRACKS && used; i++) {
        e1_track_t *t = &L->t[i];
        if (t->state == E1_TR_FREE)
            continue;
        uint16_t prev = NB;
        for (uint16_t b = t->head; b != NB;) {
            uint16_t nx = L->next[b];
            if (b >= OWN) { /* into an own block, same place in the chain */
                uint16_t m = L->free_head;
                L->free_head = L->next[m];
                L->free_blocks--;
                const uint16_t *src = L->extra[b - OWN];
                for (int k = 0; k < BLK; k++)
                    L->pool[m][k] = src[k];
                L->next[m] = nx;
                if (prev == NB)
                    t->head = m;
                else
                    L->next[prev] = m;
                if (t->tail == b)
                    t->tail = m;
                if (t->cache_blk == b)
                    t->cache_blk = m;
                b = m;
                used--;
            }
            prev = b;
            b = nx;
        }
    }
    L->free_blocks = (uint16_t)(L->free_blocks - L->xfree);
    L->xfree = 0;
    L->xfree_head = NB;
    L->nx = 0;
    L->extra = 0;
    return 1;
}

uint32_t e1_loop_service(e1_looper_t *L, uint32_t now_ms)
{
    uint32_t dt = now_ms - L->now_ms, ev = 0;
    L->now_ms = now_ms;
    const e1_clock_t *k = L->clk;
    for (int i = 0; i < E1_LOOP_TRACKS; i++) {
        e1_track_t *t = &L->t[i];
        switch (t->state) {
        case E1_TR_COUNTIN:
            if (k->jumps != t->jumps) { /* Start / SPP: count in from the new position */
                t->jumps = k->jumps;
                t->start = ceil_to(k->pos, t->q);
            }
            if ((int32_t)(k->pos - t->start) < 0)
                break;
            t->state = E1_TR_REC;
            t->n = 0;
            t->t0 = t->start;
            t->held = L->ctl->pos[t->slot];
            /* fall through */
        case E1_TR_REC:
            if (t->mode != E1_LM_NOSYNC && k->jumps != t->jumps) {
                finish(L, t);
                break;
            }
            if (t->mode == E1_LM_FIXED)
                ev |= rec_fixed(L, t);
            else if (t->mode == E1_LM_FREE)
                rec_upto(L, t, (k->pos - t->t0) / t->step);
            else
                rec_upto(L, t, (now_ms - t->t0) / t->step);
            break;
        case E1_TR_LOOP:
            if (!L->playing)
                break;
            if (t->mode == E1_LM_NOSYNC)
                t->phase = (uint32_t)(((uint64_t)t->phase + dt) % t->len);
            ev |= play(L, t);
            break;
        default:
            break;
        }
    }
    return ev;
}

void e1_loop_capture(e1_looper_t *L, int on)
{
    int v = on == 2 ? !L->capture : on != 0;
    if (L->capture && !v)
        for (int i = 0; i < E1_LOOP_TRACKS; i++)
            if (L->t[i].state == E1_TR_REC || L->t[i].state == E1_TR_COUNTIN)
                finish(L, &L->t[i]);
    L->capture = (uint8_t)v;
}

void e1_loop_play(e1_looper_t *L, int on)
{
    L->playing = (uint8_t)(on == 2 ? !L->playing : on != 0);
}

void e1_loop_clear(e1_looper_t *L, int ctl)
{
    for (int i = 0; i < E1_LOOP_TRACKS; i++)
        if (L->t[i].state != E1_TR_FREE && (ctl < 0 || L->t[i].slot >> 1 == ctl))
            track_free(L, &L->t[i]);
}

void e1_loop_turned(e1_looper_t *L, int ctl, int d)
{
    if (ctl < 0 || ctl >= E1_CONTROLS)
        return;
    int slot = slot_of(L, ctl, d);
    e1_track_t *t = find(L, slot);
    if (t && t->hold_off) {
        if (L->now_ms - t->touch_ms < E1_LOOP_TOUCH_MS) {
            t->touch_ms = L->now_ms; /* the same gesture, still going */
            return;
        }
        t->hold_off = 0;
    }
    if (!L->capture) {
        if (t)
            track_free(L, t); /* the hand takes over: the loop is erased */
        return;
    }
    if (t && (t->state == E1_TR_REC || t->state == E1_TR_COUNTIN)) {
        t->touch_ms = L->now_ms;
        return;
    }
    start_rec(L, slot);
}

int e1_loop_tap(e1_looper_t *L, int ctl, int d)
{
    if (!L->capture || ctl < 0 || ctl >= E1_CONTROLS)
        return 0;
    int slot = slot_of(L, ctl, d);
    e1_track_t *t = find(L, slot);
    if (t && (t->state == E1_TR_REC || t->state == E1_TR_COUNTIN))
        finish(L, t);
    else
        start_rec(L, slot);
    return 1;
}

int e1_loop_progress(const e1_looper_t *L, const e1_track_t *t)
{
    if (!t || t->state != E1_TR_LOOP || !t->len)
        return 0;
    return (int)((uint64_t)phase_of(L, t) * 256u / t->len);
}

int e1_loop_used(const e1_looper_t *L)
{
    int n = 0;
    for (int i = 0; i < E1_LOOP_TRACKS; i++)
        n += L->t[i].state != E1_TR_FREE;
    return n;
}

int e1_loop_busy(const e1_looper_t *L)
{
    int n = 0;
    for (int i = 0; i < E1_LOOP_TRACKS; i++)
        n += L->t[i].state == E1_TR_REC || L->t[i].state == E1_TR_COUNTIN;
    return n;
}

uint32_t e1_loop_free_s(const e1_looper_t *L)
{
    return (uint32_t)L->free_blocks * BLK / E1_LOOP_RATE_HZ;
}
