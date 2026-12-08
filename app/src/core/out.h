/*
 * Compagnon core: live positions -> MIDI bytes. Adapted from Swell's out.c
 * (MIT, Charles Vestal): latest value only, dedupe, per-port byte budget,
 * round-robin.
 *
 * Each service call:
 *   1. Latch: every dirty slot (ctl.h) is mapped to output units. If that
 *      differs from what the receiver has (known[]), or the slot is forced,
 *      it becomes the value owed on every port of the destination, and the
 *      whole link ring is marked as knowing it. A value that changes again
 *      before it got out replaces the one owed: nothing stale is queued.
 *   2. Send: slots are visited round-robin from where the last call
 *      stopped. A port that refuses (no budget, or write() full) is skipped
 *      for the rest of the call.
 *
 * Messages (channel n, no running status):
 *   CC7    Bn cc v
 *   CC14   Bn msb (v >> 7)  Bn lsb (v & 127), always MSB first (MIDI 1.0)
 *
 * Budgets: TRS 2000 of its 3125 bytes/s, USB 20000 bytes/s, burst 96.
 */
#ifndef E1_OUT_H
#define E1_OUT_H
#include <stdint.h>
#include "ctl.h"

#define E1_OUT_PORTS 3              /* 0 TRS 1, 1 TRS 2, 2 USB (bit n of a mask) */
#define E1_OUT_RATE_TRS 2000u
#define E1_OUT_RATE_USB 20000u
#define E1_OUT_BURST 96u

/* Queue len bytes on port (0..2): 1 if all accepted, 0 if no room. */
typedef int (*e1_write_fn)(void *ctx, int port, const uint8_t *bytes, int len);

typedef struct {
    uint32_t last_ms;
    uint32_t budget[E1_OUT_PORTS];
    uint32_t frac[E1_OUT_PORTS];
    uint16_t owed[E1_SLOTS];        /* the output value owed */
    uint8_t pend[E1_SLOTS];         /* ports still owed it */
    uint16_t rr;                    /* round-robin start */
    uint32_t bytes_out[E1_OUT_PORTS];
} e1_out_t;

void e1_out_init(e1_out_t *o, uint32_t now_ms);
void e1_out_service(e1_out_t *o, e1_ctl_t *c, uint32_t now_ms, e1_write_fn write, void *ctx);
/* Slots still owed something (tests, the OLED's activity dot). */
int e1_out_pending(const e1_out_t *o);
/* The message for slot s at output value v; returns its length (<= 6). */
int e1_out_msg(const e1_ctl_t *c, int s, uint16_t v, uint8_t *buf);

#endif
