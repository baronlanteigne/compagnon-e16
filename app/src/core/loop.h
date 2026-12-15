/*
 * Compagnon core: the looper (spec/looper.md). Records knob movements and
 * plays them back in a loop, free (No Sync) or against the clock (Free
 * Sync, Fixed Sync).
 *
 * Portable C99, no malloc, no hardware. The app and the host tests drive
 * it the same way:
 *
 *   e1_loop_init(L, ctl, clk, now);
 *   e1_clock_tick(clk, ...);  e1_loop_service(L, now);   every pass
 *   e1_loop_turned(L, ctl, d)    after every hand turn of a control
 *   e1_loop_tap(L, ctl, d)       on a tap: 1 if the looper took it
 *   e1_loop_capture / e1_loop_play / e1_loop_clear       commands
 *
 * Tracks: one per slot (ctl.h: control * 2 + dest), E1_LOOP_TRACKS at
 * most. A track takes the scene's looper settings when its recording
 * starts and keeps them.
 *
 * Storage: positions (0..E1_VMAX) sampled about E1_LOOP_RATE_HZ times a
 * second: every E1_LOOP_STEP_MS in No Sync, every e1_clock_step_for()
 * clocks (a divisor of a beat) in the synced modes. Samples live in a
 * shared pool of E1_LOOP_BLOCKS blocks of E1_LOOP_BLOCK, chained per
 * track and taken as a recording grows. Playback interpolates linearly
 * between samples.
 *
 * Lent memory: the app lends the scene file's buffer (e1_loop_lend) for
 * up to E1_LOOP_XMAX more blocks, used once the looper's own run out. To
 * load, save or take an editor Send, it asks for it back
 * (e1_loop_reclaim): what's recorded there moves into free blocks of the
 * looper's own, or the reclaim fails and nothing changes.
 *
 * Recording (capture armed; a turn or a tap starts one, a tap on the same
 * knob or capture off ends it, as do E1_LOOP_MAX_MS and a full pool):
 *   No Sync   from the first turn; the loop is exactly what was recorded,
 *             in ms, and plays from its start the moment recording ends.
 *   Free      sampled from the first turn; the loop starts on the next
 *             quantum (bar or beat) after it, what came before goes to the
 *             loop's end; the end is rounded to the nearest quantum (at
 *             least one): short -> the last value held, long -> trimmed.
 *   Fixed     a count-in to the next quantum (bar or phrase = 4 bars),
 *             then exactly the set length; the whole length is taken from
 *             the pool at the start (refused if it isn't there, or if it's
 *             over E1_LOOP_MAX_MS). Overdub on: it keeps cycling, a knob
 *             turned in the last E1_LOOP_TOUCH_MS is recorded over what's
 *             there, an untouched one plays the loop; until tap / capture
 *             off.
 * A synced recording ends where it is when the clock jumps (Start, Stop,
 * Song Position).
 *
 * Playback (playing on): synced loops at (clock position - loop start)
 * mod length, so they stay locked to the clock; No Sync loops at their own
 * ms phase, which only advances while playing. Playing off: every loop
 * holds where it is. Smoothing at the loop point (spec/looper.md): Tail
 * ramps the end to the start value; Wrap fades end and start to their
 * midpoint.
 *
 * A turn while capture is off erases that slot's loop (the hand value
 * applies), as stock. A recording that ends while its knob is still
 * turning (length reached, capture off) ignores that knob's turns until
 * the hand pauses for E1_LOOP_TOUCH_MS: the gesture that ran past the end
 * neither starts a new recording nor erases the loop.
 */
#ifndef E1_LOOP_H
#define E1_LOOP_H
#include <stdint.h>
#include "clock.h"
#include "ctl.h"

#define E1_LOOP_TRACKS 32
#define E1_LOOP_BLOCK 64            /* samples per block */
#define E1_LOOP_BLOCKS 144          /* 18 KB of samples (was 20: 2 KB went to Dest 2's short labels) */
#define E1_LOOP_RATE_HZ 50u
#define E1_LOOP_STEP_MS (1000u / E1_LOOP_RATE_HZ)
#define E1_LOOP_MAX_MS 60000u       /* per recording */
#define E1_LOOP_TOUCH_MS 150u       /* overdub: a turn this recent is the hand's */
#define E1_LOOP_XMAX 128            /* lent blocks at most (a 16 KB buffer) */
#define E1_LOOP_NO_BLOCK 0xFFFFu

/* Track states. */
enum { E1_TR_FREE, E1_TR_COUNTIN, E1_TR_REC, E1_TR_LOOP };

/* Events for the app (e1_looper_t.ev, cleared by the app). */
#define E1_LEV_FULL 1u     /* a recording stopped or didn't start: the pool is full */
#define E1_LEV_LONG 2u     /* a Fixed Sync length over E1_LOOP_MAX_MS: not started */
#define E1_LEV_TRACKS 4u   /* every track in use: not started */
#define E1_LEV_MAXLEN 8u   /* a recording reached E1_LOOP_MAX_MS */

typedef struct {
    uint8_t state;         /* E1_TR_* */
    uint8_t mode;          /* E1_LM_*, from the scene at the start */
    uint8_t smode, stime, odub;
    uint8_t filled;        /* Fixed: the first pass is complete (overdub cycles) */
    uint8_t hold_off;      /* ended under a turning hand: turns are ignored till it pauses */
    uint16_t slot;
    uint16_t head, tail;   /* the block chain */
    uint16_t nblk;
    uint16_t cache_blk;    /* chain walk cache: block cache_bi of the chain */
    uint16_t cache_bi;
    uint16_t skip;         /* samples skipped at the chain's start */
    uint16_t n;            /* REC: samples written; LOOP: samples in the loop */
    uint16_t ofs;          /* LOOP: phase 0 is sample ofs */
    uint16_t maxn;         /* REC: the most samples */
    uint16_t first, last;  /* LOOP: the values at phase 0 and at the end */
    uint16_t held;         /* REC: the last value written */
    uint32_t step;         /* clocks (synced) or ms (No Sync) per sample */
    uint32_t t0;           /* REC: when sample 0 was (clocks or ms) */
    uint32_t start;        /* synced: the loop's start position (a quantum) */
    uint32_t len;          /* LOOP: n * step; Fixed: the set length */
    uint32_t q;            /* synced: the quantum */
    uint32_t phase;        /* No Sync: ms into the loop */
    uint32_t done;         /* Fixed overdub: absolute samples handled */
    uint32_t jumps;        /* the clock's jumps when this started */
    uint32_t touch_ms;     /* the last hand turn */
} e1_track_t;

typedef struct {
    e1_ctl_t *ctl;
    const e1_clock_t *clk;
    uint8_t capture, playing;
    uint32_t ev;           /* E1_LEV_*: the app reads and clears */
    uint32_t now_ms, last_ms;
    uint16_t free_blocks;  /* own + lent */
    uint16_t free_head;    /* own blocks: 0 .. E1_LOOP_BLOCKS - 1 */
    uint16_t xfree_head;   /* lent: E1_LOOP_BLOCKS .. + nx - 1 */
    uint16_t xfree, nx;    /* lent blocks free, lent blocks in all */
    uint16_t (*extra)[E1_LOOP_BLOCK]; /* the lent buffer, or 0 */
    uint16_t next[E1_LOOP_BLOCKS + E1_LOOP_XMAX];
    e1_track_t t[E1_LOOP_TRACKS];
    uint16_t pool[E1_LOOP_BLOCKS][E1_LOOP_BLOCK];
} e1_looper_t;

/* Empty, capture off, playing on, nothing lent. */
void e1_loop_init(e1_looper_t *L, e1_ctl_t *ctl, const e1_clock_t *clk, uint32_t now_ms);
/* Lends buf (bytes long) as more pool, until e1_loop_reclaim(). Ignored
 * while something is already lent. */
void e1_loop_lend(e1_looper_t *L, void *buf, uint32_t bytes);
/* Gives the lent buffer back, moving what's recorded there into the
 * looper's own blocks: 1 if done (or nothing was lent), 0 if the loops
 * don't fit in the looper's own memory (nothing changed). */
int e1_loop_reclaim(e1_looper_t *L);
/* A block's samples (own or lent). */
uint16_t *e1_loop_block(e1_looper_t *L, uint16_t b);
/* Records and plays; returns E1_EV_VALUES if a position moved. */
uint32_t e1_loop_service(e1_looper_t *L, uint32_t now_ms);
/* on: 0 off, 1 on, 2 toggle. Capture off ends every recording and
 * cancels every count-in. */
void e1_loop_capture(e1_looper_t *L, int on);
void e1_loop_play(e1_looper_t *L, int on);
/* Erases control ctl's loops (both slots), or every loop if ctl < 0. */
void e1_loop_clear(e1_looper_t *L, int ctl);
/* A hand turned control ctl, its dest d (e1_ctl_shown_dest). */
void e1_loop_turned(e1_looper_t *L, int ctl, int d);
/* A tap on control ctl: while capture is on, starts or ends its
 * recording (a count-in is cancelled) and returns 1; else 0. */
int e1_loop_tap(e1_looper_t *L, int ctl, int d);

/* For the display. */
const e1_track_t *e1_loop_track(const e1_looper_t *L, int slot);
/* A LOOP track's position in its loop, 0-255. */
int e1_loop_progress(const e1_looper_t *L, const e1_track_t *t);
int e1_loop_used(const e1_looper_t *L);          /* tracks in use */
int e1_loop_busy(const e1_looper_t *L);          /* tracks recording or counting in */
uint32_t e1_loop_free_s(const e1_looper_t *L);   /* seconds of pool left, about */

#endif
