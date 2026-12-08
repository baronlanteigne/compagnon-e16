/* Compagnon core: encoder acceleration (accel.h has the contract). */
#include "accel.h"
#include "model.h"

/* Position units per step, by mode (E1_ACC_* order). */
static const uint16_t base_units[E1_ACC_COUNT - 1] = {
    E1_STEP_BASE / 8, E1_STEP_BASE / 4, E1_STEP_BASE / 2,       /* Div8 Div4 Div2 */
    E1_STEP_BASE, E1_STEP_BASE, E1_STEP_BASE, E1_STEP_BASE,      /* Acc0-Acc3 */
    E1_STEP_BASE * 2, E1_STEP_BASE * 4, E1_STEP_BASE * 6,        /* LSp2 LSp4 LSp6 */
};

/* Acc1-Acc3: multiplier (x100) = 100 + (rate - RATE_FLOOR) * gain, capped.
 * Below RATE_FLOOR steps/s there's no acceleration. First guess. */
#define RATE_FLOOR 10u
static const uint16_t gain_x100[3] = {4, 10, 22};
static const uint16_t cap_x100[3] = {300, 600, 1200};

void e1_accel_reset(e1_accel_t *a)
{
    a->last_ms = 0;
    a->rate = 0;
    a->dir = 0;
}

int32_t e1_accel_delta(e1_accel_t *a, uint8_t mode, int steps, uint32_t now_ms)
{
    if (steps == 0)
        return 0;
    if (mode >= E1_ACC_SCENE)
        mode = E1_ACC_ACC0;
    int8_t dir = steps > 0 ? 1 : -1;
    uint32_t n = (uint32_t)(steps > 0 ? steps : -steps);

    uint32_t dt = now_ms - a->last_ms;
    if (dir != a->dir || dt > E1_ACCEL_IDLE_MS) {
        a->rate = 0;
    } else {
        if (dt == 0)
            dt = 1;
        uint32_t r = n * 1000u / dt;
        a->rate = (a->rate * 3u + r) / 4u;
    }
    a->dir = dir;
    a->last_ms = now_ms;

    uint32_t mult = 100;
    if (mode >= E1_ACC_ACC1 && mode <= E1_ACC_ACC3 && a->rate > RATE_FLOOR) {
        int k = mode - E1_ACC_ACC1;
        mult = 100u + (a->rate - RATE_FLOOR) * gain_x100[k];
        if (mult > cap_x100[k])
            mult = cap_x100[k];
    }
    int32_t d = (int32_t)(n * base_units[mode] * mult / 100u);
    return dir > 0 ? d : -d;
}
