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
 */
#ifndef E1_ACCEL_H
#define E1_ACCEL_H
#include <stdint.h>

#define E1_STEP_BASE 128
#define E1_ACCEL_IDLE_MS 150u

typedef struct {
    uint32_t last_ms;
    uint32_t rate;   /* smoothed steps per second */
    int8_t dir;      /* last direction: -1, 0, 1 */
} e1_accel_t;

void e1_accel_reset(e1_accel_t *a);

/* steps encoder steps (clockwise positive) read at now_ms, in mode (an
 * E1_ACC_* other than SCENE): the position change, signed. 0 steps -> 0. */
int32_t e1_accel_delta(e1_accel_t *a, uint8_t mode, int steps, uint32_t now_ms);

#endif
