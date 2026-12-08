/*
 * Compagnon core: the clock. The musical position the looper's synced modes
 * record and play against. After Swell's engine (MIT, Charles Vestal).
 *
 * Portable C99, no malloc, no hardware. The app and the host tests drive
 * it the same way:
 *
 *   e1_clock_init(k, now);
 *   e1_clock_midi(k, now, bytes, len);   every received message (F8 FA FB
 *                                        FC F2 matter, the rest is ignored)
 *   e1_clock_tick(k, now, bpm_x10);      every loop pass, with the scene's
 *                                        internal tempo
 *
 * Time `now` is a free-running uint32_t in microseconds (wraps; every
 * comparison is wrap-safe). The app passes millis() * 1000.
 *
 * Position: clocks, E1_PPQN per beat (quarter note), counted from
 * transport start. 4/4: a bar is 4 beats.
 *
 * Source:
 *   - EXTERNAL while a MIDI clock tick (F8) arrived in the last
 *     E1_EXT_TIMEOUT_US, from any input. The position advances only while
 *     the transport runs (after FA Start = position 0, or FB Continue);
 *     FC Stop puts it at 0 and holds it there; F2 Song Position sets it
 *     (1 unit = 6 MIDI clocks). After FA / FB / F2 the next F8 *is* the
 *     stored position (it doesn't advance), as MIDI defines it. Between
 *     ticks the position is interpolated with the tempo measured over the
 *     last E1_TICK_HIST ticks, but never past the next tick.
 *   - INTERNAL otherwise: the position free-runs at bpm_x10 from wherever
 *     it was (no jump when an external clock stops), the fractional part
 *     carried so it never drifts however the passes jitter.
 *
 * jumps counts the discontinuities (Start, Stop, Song Position, the first
 * tick after Start / Continue): a recording against the position ends
 * when it moves on.
 */
#ifndef E1_CLOCK_H
#define E1_CLOCK_H
#include <stdint.h>

#define E1_PPQN 480u
#define E1_BAR (4u * E1_PPQN)
#define E1_CLK_PER_TICK (E1_PPQN / 24u) /* clocks per MIDI clock tick */
#define E1_EXT_TIMEOUT_US 500000u
#define E1_TICK_HIST 48

typedef struct {
    /* ---- read freely, don't write ---- */
    uint8_t ext;          /* following an external clock */
    uint8_t running;      /* the position is advancing */
    uint16_t bpm_x10;     /* the tempo in use (measured when external) */
    uint32_t pos;         /* clocks since start */
    uint32_t jumps;       /* discontinuities so far */
    /* ---- internal ---- */
    uint32_t last_us, last_tick_us, tick_period_us, frac, tick_pos;
    uint8_t xf, tick_n, tick_i;
    uint32_t tick_hist[E1_TICK_HIST + 1];
} e1_clock_t;

void e1_clock_init(e1_clock_t *k, uint32_t now_us, uint16_t bpm_x10);
/* 1 if msg was a clock / transport message. */
int e1_clock_midi(e1_clock_t *k, uint32_t now_us, const uint8_t *msg, int len);
void e1_clock_tick(e1_clock_t *k, uint32_t now_us, uint16_t bpm_x10);

/* Clocks per step for about rate_hz samples a second at bpm_x10: the
 * divisor of E1_PPQN nearest to it (so beats and bars hold whole steps). */
uint32_t e1_clock_step_for(uint16_t bpm_x10, uint32_t rate_hz);
/* Milliseconds -> clocks at bpm_x10 (rounded). */
uint32_t e1_clock_ms_to_clocks(uint32_t ms, uint16_t bpm_x10);

#endif
