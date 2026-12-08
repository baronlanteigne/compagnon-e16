/* Compagnon core: the clock (clock.h has the contract). */
#include "clock.h"

/* Internal clock: 480 clocks/beat * bpm_x10/600 beats/s = bpm_x10 * 4 /
 * 5e6 clocks/us; the accumulator counts in 1/5e6 clock. */
#define CLK_DEN 5000000u

#define XF_RUN 1u   /* Start / Continue received, no Stop since */
#define XF_FIRST 2u /* the next F8 is at tick_pos (doesn't advance) */

static void set_pos(e1_clock_t *k, uint32_t p)
{
    k->pos = p;
    k->jumps++;
}

static void go_internal(e1_clock_t *k)
{
    k->ext = 0;
    k->xf = 0;
    k->tick_period_us = 0;
    k->tick_n = 0;
    k->frac = 0;
}

void e1_clock_init(e1_clock_t *k, uint32_t now_us, uint16_t bpm_x10)
{
    uint8_t *b = (uint8_t *)k;
    for (unsigned i = 0; i < sizeof *k; i++)
        b[i] = 0;
    k->last_us = now_us;
    k->last_tick_us = now_us;
    k->running = 1;
    k->bpm_x10 = bpm_x10;
}

/* A tick at now into the history; the period is the history's span over
 * the intervals in it (millisecond stamps: one interval alone can't get
 * the tempo closer than a few %). */
static void tick_measure(e1_clock_t *k, uint32_t now)
{
    k->tick_hist[k->tick_i] = now;
    k->tick_i = (uint8_t)((k->tick_i + 1u) % (E1_TICK_HIST + 1u));
    if (k->tick_n < E1_TICK_HIST + 1u)
        k->tick_n++;
    if (k->tick_n < 2)
        return;
    uint32_t oldest = k->tick_hist[(k->tick_i + (E1_TICK_HIST + 1u) - k->tick_n) % (E1_TICK_HIST + 1u)];
    uint32_t n = k->tick_n - 1u;
    k->tick_period_us = ((now - oldest) + n / 2u) / n;
    if (!k->tick_period_us)
        k->tick_period_us = 1;
}

static void ext_tick(e1_clock_t *k, uint32_t now)
{
    if (!k->ext) {
        k->ext = 1;
        k->tick_period_us = 0;
        k->tick_n = 0;
        if (!(k->xf & XF_FIRST))
            k->tick_pos = k->pos; /* carry on from here */
    }
    tick_measure(k, now);
    k->last_tick_us = now;
    if (!(k->xf & XF_RUN))
        return;
    if (k->xf & XF_FIRST) {
        k->xf &= (uint8_t)~XF_FIRST;
        set_pos(k, k->tick_pos);
    } else {
        k->tick_pos += E1_CLK_PER_TICK;
        if ((int32_t)(k->tick_pos - k->pos) > 0)
            k->pos = k->tick_pos;
    }
}

static void update_status(e1_clock_t *k, uint16_t bpm_x10)
{
    if (k->ext) {
        k->running = (k->xf & XF_RUN) != 0;
        if (k->tick_period_us) {
            uint32_t b = (25000000u + k->tick_period_us / 2u) / k->tick_period_us;
            k->bpm_x10 = (uint16_t)(b > 0xFFFFu ? 0xFFFFu : b);
        }
    } else {
        k->running = 1;
        k->bpm_x10 = bpm_x10;
    }
}

int e1_clock_midi(e1_clock_t *k, uint32_t now_us, const uint8_t *msg, int len)
{
    if (len < 1)
        return 0;
    switch (msg[0]) {
    case 0xF8:
        ext_tick(k, now_us);
        break;
    case 0xFA: /* Start: position 0; the next tick is the downbeat */
        set_pos(k, 0);
        k->tick_pos = 0;
        k->xf |= XF_RUN | XF_FIRST;
        break;
    case 0xFB: /* Continue: from where Song Position (or Stop) put it */
        k->tick_pos = k->pos;
        k->xf |= XF_RUN | XF_FIRST;
        break;
    case 0xFC: /* Stop: back to 0, held there */
        k->xf &= (uint8_t)~(XF_RUN | XF_FIRST);
        set_pos(k, 0);
        k->tick_pos = 0;
        break;
    case 0xF2: /* Song Position: 1 unit = 6 MIDI clocks */
        if (len < 3)
            return 1;
        {
            uint32_t spp = (uint32_t)(msg[1] & 0x7F) | ((uint32_t)(msg[2] & 0x7F) << 7);
            uint32_t p = spp * 6u * E1_CLK_PER_TICK;
            set_pos(k, p);
            k->tick_pos = p;
            k->xf |= XF_FIRST;
        }
        break;
    default:
        return 0;
    }
    update_status(k, k->bpm_x10);
    return 1;
}

void e1_clock_tick(e1_clock_t *k, uint32_t now_us, uint16_t bpm_x10)
{
    uint32_t dt = now_us - k->last_us;
    k->last_us = now_us;
    if (k->ext && (uint32_t)(now_us - k->last_tick_us) >= E1_EXT_TIMEOUT_US)
        go_internal(k); /* the position carries on from where it is */

    if (!k->ext) {
        uint64_t acc = (uint64_t)dt * bpm_x10 * 4u + k->frac;
        k->pos += (uint32_t)(acc / CLK_DEN);
        k->frac = (uint32_t)(acc % CLK_DEN);
    } else if ((k->xf & (XF_RUN | XF_FIRST)) == XF_RUN && k->tick_period_us) {
        uint32_t el = now_us - k->last_tick_us;
        uint64_t ip = ((uint64_t)el * E1_CLK_PER_TICK) / k->tick_period_us;
        if (ip > E1_CLK_PER_TICK - 1u)
            ip = E1_CLK_PER_TICK - 1u;
        uint32_t to = k->tick_pos + (uint32_t)ip;
        if ((int32_t)(to - k->pos) > 0)
            k->pos = to;
    }
    update_status(k, bpm_x10);
}

uint32_t e1_clock_step_for(uint16_t bpm_x10, uint32_t rate_hz)
{
    static const uint16_t div[] = {1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 16, 20, 24, 30, 32, 40, 48, 60, 80, 96, 120, 160, 240, 480};
    if (!rate_hz)
        rate_hz = 1;
    /* clocks per second = bpm_x10 * 0.8; per step: that / rate, in 1/1000 */
    uint32_t want = (uint32_t)bpm_x10 * 800u / rate_hz;
    uint32_t best = div[0], bd = 0xFFFFFFFFu;
    for (unsigned i = 0; i < sizeof div / sizeof div[0]; i++) {
        uint32_t v = div[i] * 1000u, d = v > want ? v - want : want - v;
        if (d < bd) {
            bd = d;
            best = div[i];
        }
    }
    return best;
}

uint32_t e1_clock_ms_to_clocks(uint32_t ms, uint16_t bpm_x10)
{
    /* clocks = ms * bpm_x10 * 0.0008 */
    return (uint32_t)(((uint64_t)ms * bpm_x10 * 8u + 5000u) / 10000u);
}
