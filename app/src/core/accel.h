/*
 * Compagnon core: encoder steps -> position change, per stock encoder mode.
 *
 * Stock (manual, "Mode"): Div8 / Div4 / Div2 divide the resolution by 8, 4
 * or 2; Acc0 is plain; Acc1-Acc3 accelerate with turning speed (3 is the
 * most); LSp2 / LSp4 / LSp6 step in 2, 4 or 6 increments.
 *
 * Base: one Acc0 step = E1_STEP_BASE position units = 1/128 of the range,
 * so a 0-127 destination moves one value per step. Stock's curves are
 * closed: the acceleration table (accel.c) is a first guess, to be tuned by
 * ear against stock (phase 2, "acceleration feels like stock").
 *
 * Speed: the rate of steps per second, smoothed; a pause longer than
 * E1_ACCEL_IDLE_MS or a change of direction starts slow again.
 *
 * Fine1-3 (not stock): turned slowly, one step = one output value of the
 * dest (full 14-bit on a CC14 dest, one value on a CC7 one); spun faster,
 * up to E1_FINE_CAP position units a step (about 1/25 of the range) in
 * Fine2, half that in Fine1, 1.6 x in Fine3 (1/16). The curve: accel.c.
 */
#ifndef E1_ACCEL_H
#define E1_ACCEL_H
#include <stdint.h>

#define E1_STEP_BASE 128
#define E1_ACCEL_IDLE_MS 150u
#define E1_FINE_CAP 640

typedef struct {
    uint32_t last_ms;
    uint32_t rate;   /* smoothed steps per second */
    int8_t dir;      /* last direction: -1, 0, 1 */
} e1_accel_t;

void e1_accel_reset(e1_accel_t *a);

/* steps encoder steps (clockwise positive) read at now_ms, in mode (an
 * E1_ACC_* other than SCENE): the position change, signed. 0 steps -> 0. */
int32_t e1_accel_delta(e1_accel_t *a, uint8_t mode, int steps, uint32_t now_ms);

/* Fine1-3 (mode): steps read at now_ms, for a dest of span output values
 * (|max - min|; < 1 counts as 1): the change in output values, signed, at
 * least one a step. 0 steps -> 0. */
int32_t e1_accel_fine(e1_accel_t *a, uint8_t mode, int steps, uint32_t now_ms, int32_t span);

#endif
