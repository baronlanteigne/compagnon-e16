/* Compagnon host tests: the portable core (src/core). Run: test/run_tests.ps1 */
#include <stdio.h>
#include <string.h>

#include "accel.h"
#include "clock.h"
#include "loop.h"
#include "ctl.h"
#include "model.h"
#include "out.h"
#include "proto.h"
#include "router.h"
#include "store.h"
#include "editor.h"
#include "sxq.h"
#include "menu.h"
#include "old_formats.h"

extern const e1_scene_t e1_scene_uroboros;

static int fails, checks;
#define CHECK(c)                                                              \
    do {                                                                      \
        checks++;                                                             \
        if (!(c)) {                                                           \
            fails++;                                                          \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);               \
        }                                                                     \
    } while (0)

/* ---- a fake MIDI output: records bytes per port, can refuse ---- */

typedef struct {
    uint8_t buf[3][4096];
    int len[3];
    int refuse[3];
} sink_t;

static int sink_write(void *ctx, int port, const uint8_t *b, int n)
{
    sink_t *s = ctx;
    if (s->refuse[port] || s->len[port] + n > (int)sizeof s->buf[port])
        return 0;
    memcpy(s->buf[port] + s->len[port], b, (size_t)n);
    s->len[port] += n;
    return 1;
}

static void sink_clear(sink_t *s) { memset(s, 0, sizeof *s); }

static e1_scene_t scene;
static e1_ctl_t ctl;
static e1_out_t out;
static sink_t sink;
static uint32_t now;

static void setup(void)
{
    e1_scene_default(&scene);
    e1_ctl_init(&ctl, &scene);
    e1_out_init(&out, 0);
    sink_clear(&sink);
    now = 1000;
}

static void service(void)
{
    now += 10;
    e1_out_service(&out, &ctl, now, sink_write, &sink);
}

static int has(const sink_t *s, int port, const uint8_t *m, int n)
{
    for (int i = 0; i + n <= s->len[port]; i++)
        if (memcmp(s->buf[port] + i, m, (size_t)n) == 0)
            return 1;
    return 0;
}

/* ---- tests ---- */

static void test_mapping(void)
{
    e1_dest_t d = {E1_T_CC7, 0, 0, 1, 0, 0, 0, 127, 0};
    CHECK(e1_pos_to_out(&d, 0) == 0);
    CHECK(e1_pos_to_out(&d, E1_VMAX) == 127);
    CHECK(e1_pos_to_out(&d, E1_VMAX / 2) == 63); /* 8191 is just under half */
    CHECK(e1_pos_to_out(&d, E1_VMAX / 2 + 1) == 64);
    for (int v = 0; v <= 127; v++)
        CHECK(e1_pos_to_out(&d, e1_out_to_pos(&d, (uint16_t)v)) == v);
    d.min = 100;
    d.max = 20; /* inverted */
    CHECK(e1_pos_to_out(&d, 0) == 100);
    CHECK(e1_pos_to_out(&d, E1_VMAX) == 20);
    CHECK(e1_out_to_pos(&d, 100) == 0);
    CHECK(e1_out_to_pos(&d, 20) == E1_VMAX);
    CHECK(e1_out_to_pos(&d, 127) == 0);       /* outside: clamps */
    for (int v = 20; v <= 100; v++)
        CHECK(e1_pos_to_out(&d, e1_out_to_pos(&d, (uint16_t)v)) == v);
    d.min = d.max = 5;
    CHECK(e1_out_to_pos(&d, 5) == 0);
    e1_dest_t w = {E1_T_CC14, 0, 0, 1, 33, 0, 0, 16383, 0};
    for (int v = 0; v <= 16383; v += 7)
        CHECK(e1_pos_to_out(&w, e1_out_to_pos(&w, (uint16_t)v)) == v);
}

static void test_accel(void)
{
    e1_accel_t a;
    e1_accel_reset(&a);
    CHECK(e1_accel_delta(&a, E1_ACC_ACC0, 1, 100) == 128);
    CHECK(e1_accel_delta(&a, E1_ACC_ACC0, -2, 400) == -256);
    CHECK(e1_accel_delta(&a, E1_ACC_DIV8, 1, 700) == 16);
    CHECK(e1_accel_delta(&a, E1_ACC_DIV2, 1, 1000) == 64);
    CHECK(e1_accel_delta(&a, E1_ACC_LSP6, 1, 1300) == 768);
    CHECK(e1_accel_delta(&a, E1_ACC_ACC3, 0, 1300) == 0);
    /* fast turning: Acc3 grows, Acc0 doesn't */
    e1_accel_t f0, f3;
    e1_accel_reset(&f0);
    e1_accel_reset(&f3);
    int32_t last0 = 0, last3 = 0;
    for (uint32_t t = 2000; t < 2200; t += 10) { /* 2 steps / 10 ms = 200 steps/s */
        last0 = e1_accel_delta(&f0, E1_ACC_ACC0, 2, t);
        last3 = e1_accel_delta(&f3, E1_ACC_ACC3, 2, t);
    }
    CHECK(last0 == 256);
    CHECK(last3 > 256 * 4);
    CHECK(last3 <= 256 * 12);
    /* a change of direction starts slow */
    CHECK(e1_accel_delta(&f3, E1_ACC_ACC3, -2, 2200) == -256);
    /* SCENE (unresolved) acts as Acc0 */
    CHECK(e1_accel_delta(&a, E1_ACC_SCENE, 1, 5000) == 128);

    /* Fine: slow = one output value a step, whatever the range */
    e1_accel_t f;
    e1_accel_reset(&f);
    CHECK(e1_accel_fine(&f, E1_ACC_FINE2, 1, 10000, 16383) == 1);
    CHECK(e1_accel_fine(&f, E1_ACC_FINE2, 1, 10300, 127) == 1);
    CHECK(e1_accel_fine(&f, E1_ACC_FINE2, -3, 10600, 16383) == -3);
    CHECK(e1_accel_fine(&f, E1_ACC_FINE2, 0, 10600, 16383) == 0);
    CHECK(e1_accel_fine(&f, E1_ACC_FINE2, 1, 10900, 0) == 1);
    /* spun fast: up to E1_FINE_CAP a step in Fine2, half in Fine1, 1.6 x in Fine3 */
    int32_t g14 = 0, g7 = 0, g1 = 0, g3 = 0;
    e1_accel_t h, k1, k3;
    e1_accel_reset(&f);
    e1_accel_reset(&h);
    e1_accel_reset(&k1);
    e1_accel_reset(&k3);
    for (uint32_t t = 12000; t < 12300; t += 10) { /* 1 step / 10 ms = 100 steps/s */
        g14 = e1_accel_fine(&f, E1_ACC_FINE2, 1, t, 16383);
        g7 = e1_accel_fine(&h, E1_ACC_FINE2, 1, t, 127);
        g1 = e1_accel_fine(&k1, E1_ACC_FINE1, 1, t, 16383);
        g3 = e1_accel_fine(&k3, E1_ACC_FINE3, 1, t, 16383);
    }
    CHECK(g14 == E1_FINE_CAP);
    CHECK(g7 == E1_FINE_CAP * 127 / 16383);
    CHECK(g1 == E1_FINE_CAP / 2 && g3 == E1_FINE_CAP * 16 / 10);
    /* slow: one value a step in all three */
    e1_accel_reset(&k1);
    e1_accel_reset(&k3);
    CHECK(e1_accel_fine(&k1, E1_ACC_FINE1, 1, 13000, 16383) == 1);
    CHECK(e1_accel_fine(&k3, E1_ACC_FINE3, -1, 13000, 16383) == -1);
    /* turning on: the speed builds up, never down */
    e1_accel_reset(&f);
    int32_t prev = 0, mono = 1;
    for (uint32_t t = 14000; t < 14300; t += 20) { /* 50 steps/s */
        int32_t g = e1_accel_fine(&f, E1_ACC_FINE2, 1, t, 16383);
        mono &= g >= prev;
        prev = g;
    }
    CHECK(mono && prev > 64 && prev < E1_FINE_CAP);
    /* a change of direction starts fine again */
    CHECK(e1_accel_fine(&f, E1_ACC_FINE2, -1, 14300, 16383) == -1);
}

/* Steps: equal zones, states on min..max, E1_STEP_TURN steps a state,
 * stops at the ends, push Next wraps, in-between positions send their
 * state's value once; Next without steps toggles min / max. */
static void test_push_cc(void)
{
    setup();
    uint8_t m[3];
    const uint8_t pch = (uint8_t)(scene.page[0].channel - 1), pports = scene.page[0].ports;
    CHECK(e1_ctl_push_cc(&ctl, 0, m) == -1); /* push: none */
    scene.ctl[0].push = E1_PUSH_CC_MOM;
    scene.ctl[0].push_cc = 64;
    uint16_t p0 = ctl.pos[0];
    CHECK(e1_ctl_push_cc(&ctl, 0, m) == pports && m[0] == (0xB0 | pch) && m[1] == 64 && m[2] == 127);
    CHECK(e1_ctl_push_cc(&ctl, 0, m) == pports && m[2] == 127); /* momentary: every press is "on" */
    CHECK(e1_ctl_push(&ctl, 0) == 0 && ctl.pos[0] == p0);  /* the tap moves nothing */
    scene.ctl[0].push = E1_PUSH_CC_TOG;
    scene.ctl[0].push_route = E1_ROUTE(10, E1_PORT_TRS1 | E1_PORT_USB);
    CHECK(e1_ctl_push_cc(&ctl, 0, m) == 5 && m[0] == 0xB9 && m[1] == 64 && m[2] == 127);
    CHECK(e1_ctl_push_cc(&ctl, 0, m) == 5 && m[2] == 0);
    CHECK(e1_ctl_push_cc(&ctl, 0, m) == 5 && m[2] == 127);
    CHECK(e1_ctl_shown_dest(&ctl, 0) == 0); /* the toggle's state isn't a swap */
    CHECK(e1_ctl_push_cc(&ctl, -1, m) == -1 && e1_ctl_push_cc(&ctl, E1_CONTROLS, m) == -1);

    scene.ctl[1].push = E1_PUSH_CC_MOM; /* not on a special knob */
    scene.ctl[1].special = E1_SP_RAND;
    scene.ctl[2].push_route = (uint8_t)(20 | 3 << 5); /* channel 20: the page's */
    scene.ctl[3].push_cc = 200;
    CHECK(e1_scene_sanitize(&scene) == 3);
    CHECK(scene.ctl[1].push == E1_PUSH_NONE && e1_ctl_push_cc(&ctl, 1, m) == -1);
    CHECK(scene.ctl[2].push_route == E1_ROUTE(0, 3) && scene.ctl[3].push_cc == 0);

    static uint8_t blob[E1_BLOB_SIZE];
    static e1_scene_t back;
    e1_store_encode(&scene, blob);
    const uint8_t *k0 = blob + E1_BLOB_CTLS; /* dest 1's reserved bytes */
    CHECK(k0[21] == 64 && k0[22] == 10 && k0[23] == 5 && k0[61] == E1_PUSH_CC_TOG);
    CHECK(e1_store_decode(blob, sizeof blob, E1_FMT_VERSION, &back) == 0 &&
          back.ctl[0].push_cc == 64 && back.ctl[0].push_route == E1_ROUTE(10, 5));
    blob[E1_BLOB_CTLS + 22] = 40;
    blob[E1_BLOB_CTLS + 23] = 9;
    CHECK(e1_store_decode(blob, sizeof blob, E1_FMT_VERSION, &back) == 2 && back.ctl[0].push_route == 0 &&
          back.ctl[0].push_cc == 64);
}

static void test_steps(void)
{
    int ok = 1;
    for (int n = 2; n <= E1_STEPS_MAX; n++)
        for (int i = 0; i < n; i++)
            ok &= e1_step_of(n, e1_step_pos(n, i)) == i;
    CHECK(ok);
    CHECK(e1_step_pos(5, 0) == 0 && e1_step_pos(5, 2) == 8192 && e1_step_pos(5, 4) == E1_VMAX);
    int count[5] = {0};
    for (uint32_t p = 0; p <= E1_VMAX; p++)
        count[e1_step_of(5, (uint16_t)p)]++;
    int lo = count[0], hi = count[0];
    for (int i = 1; i < 5; i++) {
        lo = count[i] < lo ? count[i] : lo;
        hi = count[i] > hi ? count[i] : hi;
    }
    CHECK(hi - lo <= 1); /* equal zones: Random picks each state as often */

    setup(); /* knob 1: CC7 1, 0-127 */
    scene.ctl[0].accel = E1_ACC_STEPS + 5 - 2;
    CHECK(e1_ctl_steps(&scene, 0) == 5);
    uint32_t t = 300000;
    CHECK(e1_ctl_turn(&ctl, 0, E1_STEP_TURN - 1, t) == 0 && ctl.pos[0] == 0);
    CHECK(e1_ctl_turn(&ctl, 0, 1, t += 10) == E1_EV_VALUES && ctl.pos[0] == e1_step_pos(5, 1));
    service();
    const uint8_t s1[] = {0xB0, 1, 32};
    CHECK(has(&sink, 2, s1, 3));
    e1_ctl_turn(&ctl, 0, 2, t += 10);  /* a change of direction starts over */
    e1_ctl_turn(&ctl, 0, -3, t += 10);
    CHECK(ctl.pos[0] == e1_step_pos(5, 1));
    e1_ctl_turn(&ctl, 0, -1, t += 10);
    CHECK(ctl.pos[0] == 0);
    e1_ctl_turn(&ctl, 0, 100, t += 10); /* spun: stops at the last state */
    CHECK(ctl.pos[0] == E1_VMAX);
    scene.ctl[0].push = E1_PUSH_NEXT;   /* Next: wraps */
    CHECK(e1_ctl_push(&ctl, 0) == E1_EV_VALUES && ctl.pos[0] == 0);
    e1_ctl_push(&ctl, 0);
    CHECK(ctl.pos[0] == e1_step_pos(5, 1));
    service();
    sink_clear(&sink);
    e1_ctl_set_pos(&ctl, 0, 0, 7000);   /* in between (morph, Random, remote): state 2's value */
    service();
    const uint8_t s2[] = {0xB0, 1, 64};
    CHECK(sink.len[2] == 3 && has(&sink, 2, s2, 3));
    e1_ctl_set_pos(&ctl, 0, 0, 7100);   /* the same state: nothing more */
    service();
    CHECK(sink.len[2] == 3);
    scene.ctl[1].push = E1_PUSH_NEXT;   /* Next without steps: min <-> max */
    CHECK(e1_ctl_push(&ctl, 1) == E1_EV_VALUES && ctl.pos[2] == E1_VMAX);
    e1_ctl_push(&ctl, 1);
    CHECK(ctl.pos[2] == 0);

    setup(); /* the sanitizer: Steps on knobs only, Next not on a special knob */
    e1_scene_sanitize(&scene);
    scene.ctl[0].accel = E1_ACC_COUNT - 1;
    CHECK(e1_scene_sanitize(&scene) == 0 && e1_ctl_steps(&scene, 0) == E1_STEPS_MAX);
    scene.accel = E1_ACC_STEPS;
    CHECK(e1_scene_sanitize(&scene) == 1 && scene.accel == E1_ACC_ACC0);
    scene.ctl[2].special = E1_SP_RAND;
    scene.ctl[2].accel = E1_ACC_STEPS;
    scene.ctl[2].push = E1_PUSH_NEXT;
    CHECK(e1_scene_sanitize(&scene) >= 1 && scene.ctl[2].push == E1_PUSH_NONE && e1_ctl_steps(&scene, 2) == 0);
}

/* A Fine knob turned slowly hits every output value once, both ways, on
 * CC14, CC7, an inverted and a narrow range; two dests go by the finer. */
static void test_fine(void)
{
    static const uint16_t lo[] = {0, 0, 127, 0, 100};
    static const uint16_t hi[] = {16383, 127, 0, 1000, 60};
    static const uint8_t ty[] = {E1_T_CC14, E1_T_CC7, E1_T_CC7, E1_T_CC14, E1_T_CC7};
    for (int r = 0; r < 5; r++) {
        setup();
        scene.ctl[0].accel = (uint8_t)(E1_ACC_FINE2 + r % 3); /* Fine2, Fine1, Fine3 */
        e1_dest_t *x = &scene.ctl[0].dest[0];
        x->type = ty[r];
        x->number2 = 33;
        x->min = lo[r];
        x->max = hi[r];
        e1_ctl_remap(&ctl);
        e1_ctl_set_out(&ctl, 0, 0, lo[r]);
        int span = lo[r] < hi[r] ? hi[r] - lo[r] : lo[r] - hi[r], sign = lo[r] < hi[r] ? 1 : -1, ok = 1;
        uint32_t t = 100000;
        for (int i = 1; i <= span && ok; i++) {
            e1_ctl_turn(&ctl, 0, 1, t += 300);
            ok = e1_pos_to_out(x, ctl.pos[0]) == lo[r] + sign * i;
        }
        CHECK(ok && ctl.pos[0] == E1_VMAX);
        for (int i = span - 1; i >= 0 && ok; i--) {
            e1_ctl_turn(&ctl, 0, -1, t += 300);
            ok = e1_pos_to_out(x, ctl.pos[0]) == lo[r] + sign * i;
        }
        CHECK(ok && ctl.pos[0] == 0);
    }
    /* Dest 1 CC7 + Dest 2 CC14: one step = one CC14 value */
    setup();
    scene.ctl[0].accel = E1_ACC_FINE2;
    scene.ctl[0].dest[1] = scene.ctl[0].dest[0];
    scene.ctl[0].dest[1].type = E1_T_CC14;
    scene.ctl[0].dest[1].number = 20;
    scene.ctl[0].dest[1].number2 = 52;
    scene.ctl[0].dest[1].max = 16383;
    e1_ctl_remap(&ctl);
    e1_ctl_turn(&ctl, 0, 1, 200000);
    CHECK(ctl.pos[0] == 1 && ctl.pos[1] == 1);
    /* the scene's mode can be Fine, never Scene */
    setup();
    e1_scene_sanitize(&scene);
    scene.accel = E1_ACC_FINE3;
    CHECK(e1_scene_sanitize(&scene) == 0 && e1_ctl_accel(&scene, 0) == E1_ACC_FINE3);
    scene.accel = E1_ACC_SCENE;
    CHECK(e1_scene_sanitize(&scene) == 1 && scene.accel == E1_ACC_ACC0);
    scene.ctl[0].accel = E1_ACC_COUNT;
    CHECK(e1_scene_sanitize(&scene) == 1 && scene.ctl[0].accel == E1_ACC_SCENE);
}

static void test_turn_cc7(void)
{
    setup();
    CHECK(e1_ctl_turn(&ctl, 0, 1, now) == E1_EV_VALUES);
    service();
    const uint8_t m[] = {0xB0, 1, 1};
    CHECK(sink.len[2] == 3 && has(&sink, 2, m, 3));
    CHECK(sink.len[0] == 0 && sink.len[1] == 0); /* page ports: USB only */
    /* turning below 0 does nothing more */
    sink_clear(&sink);
    e1_ctl_turn(&ctl, 0, -5, now + 500);
    service();
    const uint8_t z[] = {0xB0, 1, 0};
    CHECK(sink.len[2] == 3 && has(&sink, 2, z, 3));
    sink_clear(&sink);
    CHECK(e1_ctl_turn(&ctl, 0, -1, now + 1000) == 0);
    service();
    CHECK(sink.len[2] == 0);
    /* page 2 knob 3 sends on channel 2 */
    e1_ctl_set_page(&ctl, 1);
    service();
    sink_clear(&sink);
    e1_ctl_turn(&ctl, 2, 3, now + 2000);
    service();
    const uint8_t p2[] = {0xB1, 3, 3};
    CHECK(has(&sink, 2, p2, 3));
}

static void test_cc14_order(void)
{
    setup();
    e1_control_t *k = &scene.ctl[0];
    k->dest[0].type = E1_T_CC14;
    k->dest[0].number = 1;   /* MIDI 1.0: MSB on CC n, LSB on n + 32 */
    k->dest[0].number2 = 33;
    k->dest[0].max = 16383;
    e1_ctl_remap(&ctl);
    e1_ctl_set_out(&ctl, 0, -1, 0x1234); /* 4660: MSB 36, LSB 52 */
    service();
    const uint8_t msb_first[] = {0xB0, 1, 36, 0xB0, 33, 52}; /* always MSB first */
    CHECK(sink.len[2] == 6 && memcmp(sink.buf[2], msb_first, 6) == 0);
}

static void test_dual_and_swap(void)
{
    setup();
    e1_control_t *k = &scene.ctl[0];
    k->dest[1].type = E1_T_CC7;
    k->dest[1].number = 20;
    k->dest[1].max = 127;
    e1_ctl_remap(&ctl);
    /* no swap: both follow the knob */
    e1_ctl_turn(&ctl, 0, 2, now);
    service();
    const uint8_t a[] = {0xB0, 1, 2}, b[] = {0xB0, 20, 2};
    CHECK(has(&sink, 2, a, 3) && has(&sink, 2, b, 3));
    /* swap: push flips, turns move only the active one */
    k->push = E1_PUSH_SWAP;
    sink_clear(&sink);
    CHECK(e1_ctl_shown_dest(&ctl, 0) == 0);
    CHECK(e1_ctl_push(&ctl, 0) == E1_EV_VALUES);
    CHECK(e1_ctl_shown_dest(&ctl, 0) == 1);
    service();
    CHECK(sink.len[2] == 0); /* a swap sends nothing by itself */
    e1_ctl_turn(&ctl, 0, 1, now + 500);
    service();
    const uint8_t b3[] = {0xB0, 20, 3};
    CHECK(sink.len[2] == 3 && has(&sink, 2, b3, 3));
    CHECK(e1_pos_to_out(&k->dest[0], ctl.pos[0]) == 2); /* dest 1 kept its value */
    e1_ctl_push(&ctl, 0);
    CHECK(e1_ctl_shown_dest(&ctl, 0) == 0);
}

static void test_anchor(void)
{
    setup();
    e1_control_t *k = &scene.ctl[3];
    k->push = E1_PUSH_ANCHOR;
    k->dest[0].anchor = 64;
    e1_ctl_turn(&ctl, 3, 10, now);
    service();
    sink_clear(&sink);
    CHECK(e1_ctl_push(&ctl, 3) == E1_EV_VALUES);
    service();
    const uint8_t m[] = {0xB0, 4, 64};
    CHECK(sink.len[2] == 3 && has(&sink, 2, m, 3));
    /* again at the anchor: the receiver has it, nothing sent */
    sink_clear(&sink);
    e1_ctl_push(&ctl, 3);
    service();
    CHECK(sink.len[2] == 0);
}

static void test_links(void)
{
    setup();
    /* page 1 knob 1 (ch 1 CC 1) and page 3 knob 5 set to ch 1 CC 1 */
    e1_control_t *k = &scene.ctl[2 * 16 + 4];
    k->dest[0].channel = 1;
    k->dest[0].number = 1;
    k->dest[0].min = 0;
    k->dest[0].max = 100; /* a different range: linked by output value */
    e1_ctl_remap(&ctl);
    CHECK(ctl.link_next[0] == (2 * 16 + 4) * 2);
    CHECK(ctl.link_next[(2 * 16 + 4) * 2] == 0);
    e1_ctl_turn(&ctl, 0, 50, now); /* 50 steps: out 50 */
    service();
    const uint8_t m[] = {0xB0, 1, 50};
    CHECK(sink.len[2] == 3 && has(&sink, 2, m, 3)); /* sent once */
    CHECK(e1_pos_to_out(&k->dest[0], ctl.pos[(2 * 16 + 4) * 2]) == 50);
    CHECK(ctl.known[(2 * 16 + 4) * 2] == 50);
    /* page 3: the linked knob turned to where it already is sends nothing */
    e1_ctl_set_page(&ctl, 2);
    service();
    sink_clear(&sink);
    e1_ctl_set_out(&ctl, 2 * 16 + 4, -1, 50);
    service();
    CHECK(sink.len[2] == 0);
    e1_ctl_set_out(&ctl, 2 * 16 + 4, -1, 51);
    service();
    const uint8_t m2[] = {0xB0, 1, 51};
    CHECK(sink.len[2] == 3 && has(&sink, 2, m2, 3));
    CHECK(e1_pos_to_out(&scene.ctl[0].dest[0], ctl.pos[0]) == 51);
}

static void test_feedback(void)
{
    setup();
    const uint8_t in[] = {0xB0, 1, 99};
    CHECK(e1_ctl_midi_in(&ctl, in, 3) == E1_EV_VALUES);
    CHECK(e1_pos_to_out(&scene.ctl[0].dest[0], ctl.pos[0]) == 99);
    CHECK(ctl.known[0] == 99);
    service();
    CHECK(sink.len[2] == 0); /* never echoed */
    /* other channel / CC: nothing */
    const uint8_t other[] = {0xBF, 1, 5}; /* no page on channel 16 */
    CHECK(e1_ctl_midi_in(&ctl, other, 3) == 0);
    /* a turn from there goes on from the received value */
    e1_ctl_turn(&ctl, 0, 1, now);
    service();
    const uint8_t m[] = {0xB0, 1, 100};
    CHECK(has(&sink, 2, m, 3));

    /* CC14: MSB then LSB; a new MSB zeroes the LSB (MIDI 1.0) */
    setup();
    e1_control_t *k = &scene.ctl[1];
    k->dest[0].type = E1_T_CC14;
    k->dest[0].number = 34;
    k->dest[0].number2 = 2;
    k->dest[0].max = 16383;
    e1_ctl_remap(&ctl);
    const uint8_t hi[] = {0xB0, 34, 36}, lo[] = {0xB0, 2, 52};
    e1_ctl_midi_in(&ctl, hi, 3);
    CHECK(ctl.known[2] == 36 << 7);
    e1_ctl_midi_in(&ctl, lo, 3);
    CHECK(ctl.known[2] == 0x1234);
    CHECK(e1_pos_to_out(&k->dest[0], ctl.pos[2]) == 0x1234);
    const uint8_t lo2[] = {0xB0, 2, 1}, hi2[] = {0xB0, 34, 2};
    e1_ctl_midi_in(&ctl, lo2, 3);
    CHECK(ctl.known[2] == ((36 << 7) | 1));
    e1_ctl_midi_in(&ctl, hi2, 3);
    CHECK(ctl.known[2] == (2 << 7)); /* the LSB sent before it is gone */
    service();
    CHECK(sink.len[2] == 0);
}

static void test_pages_and_pc(void)
{
    setup();
    CHECK(e1_ctl_set_page(&ctl, 0) == 0); /* already there */
    CHECK(e1_ctl_set_page(&ctl, 12) == 0);
    CHECK(e1_ctl_set_page(&ctl, 4) == (E1_EV_PAGE | E1_EV_VALUES));
    service();
    CHECK(sink.len[2] == 16 * 3); /* Auto Transmit: the page's 16 knobs */
    const uint8_t m[] = {0xB4, 16, 0};
    CHECK(has(&sink, 2, m, 3));
    /* forced even though known */
    e1_ctl_set_page(&ctl, 0);
    service(); /* page 1's own Auto Transmit */
    e1_ctl_set_page(&ctl, 4);
    sink_clear(&sink);
    service();
    CHECK(sink.len[2] == 16 * 3);
    /* tx_page off: nothing */
    scene.tx_page = 0;
    sink_clear(&sink);
    e1_ctl_set_page(&ctl, 5);
    service();
    CHECK(sink.len[2] == 0);

    /* PC on the PC channel */
    scene.pc_channel = 16;
    const uint8_t pc[] = {0xCF, 2}, pc_other[] = {0xC0, 3}, pc_far[] = {0xCF, 12};
    CHECK(e1_ctl_midi_in(&ctl, pc, 2) & E1_EV_PAGE);
    CHECK(ctl.page == 2);
    CHECK(e1_ctl_midi_in(&ctl, pc_other, 2) == 0);
    CHECK(e1_ctl_midi_in(&ctl, pc_far, 2) == 0);
    CHECK(e1_ctl_midi_in(&ctl, pc, 2) == 0); /* same page: nothing, no broadcast */
    const uint8_t bank[] = {0xBF, 0, 3}, pc7[] = {0xCF, 7};
    CHECK(e1_ctl_midi_in(&ctl, bank, 3) == 0);
    uint32_t ev = e1_ctl_midi_in(&ctl, pc7, 2);
    CHECK((ev & E1_EV_SCENE) && (ev & E1_EV_PAGE));
    CHECK(ctl.scene_req == 3 && ctl.page == 7);
    /* PC off */
    scene.pc_channel = 0;
    const uint8_t pc0[] = {0xCF, 1};
    CHECK(e1_ctl_midi_in(&ctl, pc0, 2) == 0);
}

static void test_out_budget(void)
{
    setup();
    for (int p = 0; p < E1_PAGES; p++)
        scene.page[p].ports = E1_PORT_TRS1 | E1_PORT_USB;
    e1_ctl_remap(&ctl);
    for (int c = 0; c < E1_CONTROLS; c++)
        e1_ctl_set_out(&ctl, c, -1, 77);
    now += 10;
    e1_out_service(&out, &ctl, now, sink_write, &sink);
    CHECK(sink.len[0] <= (int)E1_OUT_BURST);
    CHECK(sink.len[2] <= (int)E1_OUT_BURST + 3);
    /* one simulated second at 1 ms passes: TRS stays within 2000 B/s + burst */
    for (int i = 0; i < 1000; i++) {
        now += 1;
        e1_out_service(&out, &ctl, now, sink_write, &sink);
    }
    CHECK(sink.len[0] <= 2000 + (int)E1_OUT_BURST);
    CHECK(sink.len[2] == E1_CONTROLS * 3); /* USB got everything */
    CHECK(e1_out_pending(&out) == 0 || sink.len[0] < E1_CONTROLS * 3);
    /* a refused port doesn't stop the others */
    setup();
    sink.refuse[2] = 1;
    scene.page[0].ports = E1_PORT_TRS1 | E1_PORT_USB;
    e1_ctl_remap(&ctl);
    e1_ctl_turn(&ctl, 0, 1, now);
    service();
    CHECK(sink.len[0] == 3 && sink.len[2] == 0);
    CHECK(e1_out_pending(&out) == 1);
    sink.refuse[2] = 0;
    service();
    CHECK(sink.len[2] == 3 && e1_out_pending(&out) == 0);
    /* latest value only: three turns while USB refuses -> one message */
    sink_clear(&sink);
    sink.refuse[2] = 1;
    e1_ctl_turn(&ctl, 0, 1, now + 300);
    service();
    e1_ctl_turn(&ctl, 0, 1, now + 600);
    service();
    sink.refuse[2] = 0;
    service();
    const uint8_t m[] = {0xB0, 1, 3};
    CHECK(sink.len[2] == 3 && has(&sink, 2, m, 3));
}

static void test_proto(void)
{
    e1_cmd_t c;
    const uint8_t page[] = {0xF0, 0x7D, 0x45, 0x31, 0x21, 5, 0xF7};
    CHECK(e1_proto_parse(page, sizeof page, &c) == 1 && c.cmd == 0x21 && c.n == 1 && c.data[0] == 5);
    const uint8_t swell[] = {0xF0, 0x7D, 0x53, 0x57, 0x01, 0, 0xF7};
    CHECK(e1_proto_parse(swell, sizeof swell, &c) == 0);
    const uint8_t legacy[] = {0xF0, 0x7D, 0x01, 3, 0xF7};
    CHECK(e1_proto_parse(legacy, sizeof legacy, &c) == 0);
    const uint8_t badpage[] = {0xF0, 0x7D, 0x45, 0x31, 0x21, 12, 0xF7};
    CHECK(e1_proto_parse(badpage, sizeof badpage, &c) == -E1_ERR_BAD_ARG && c.cmd == 0x21);
    const uint8_t badlen[] = {0xF0, 0x7D, 0x45, 0x31, 0x21, 0xF7};
    CHECK(e1_proto_parse(badlen, sizeof badlen, &c) == -E1_ERR_BAD_MSG);
    const uint8_t unknown[] = {0xF0, 0x7D, 0x45, 0x31, 0x55, 0xF7};
    CHECK(e1_proto_parse(unknown, sizeof unknown, &c) == -E1_ERR_BAD_CMD);
    const uint8_t nocmd[] = {0xF0, 0x7D, 0x45, 0x31, 0xF7};
    CHECK(e1_proto_parse(nocmd, sizeof nocmd, &c) == -E1_ERR_BAD_MSG && c.cmd == 0);
    const uint8_t label[] = {0xF0, 0x7D, 0x45, 0x31, 0x30, 2, 'g', 'r', 'a', 'v', 'i', 't', 'y', 0xF7};
    CHECK(e1_proto_parse(label, sizeof label, &c) == 1 && c.n == 8);
    const uint8_t label_long[] = {0xF0, 0x7D, 0x45, 0x31, 0x30, 2, 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 0xF7};
    CHECK(e1_proto_parse(label_long, sizeof label_long, &c) == -E1_ERR_BAD_MSG);
    const uint8_t clear_all[] = {0xF0, 0x7D, 0x45, 0x31, 0x12, 0x7F, 0xF7};
    CHECK(e1_proto_parse(clear_all, sizeof clear_all, &c) == 1);
    const uint8_t req[] = {0xF0, 0x7D, 0x45, 0x31, 0x7E, 0xF7};
    CHECK(e1_proto_parse(req, sizeof req, &c) == 1 && c.cmd == 0x7E);

    uint8_t o[E1_PROTO_MAX];
    const uint8_t ack[] = {0xF0, 0x7D, 0x45, 0x31, 0x70, 0x21, 3, 0xF7};
    CHECK(e1_proto_ack(o, 0x21, 3) == 8 && memcmp(o, ack, 8) == 0);
    e1_state_t st = {0, 4, E1_NO_PRESET, 1, 0, 1, 130};
    const uint8_t sm[] = {0xF0, 0x7D, 0x45, 0x31, 0x60, 0, 4, 0x7F, 1, 0, 1, 2, 0xF7};
    CHECK(e1_proto_state(o, &st) == 13 && memcmp(o, sm, 13) == 0);
    const uint8_t lp[] = {0xF0, 0x7D, 0x01, 1, 0xF7};
    CHECK(e1_proto_page_legacy(o, 0) == 5 && memcmp(o, lp, 5) == 0); /* page 1 = byte 1 */
    e1_proto_page_legacy(o, 11);
    CHECK(o[3] == 12);
}

static void test_router(void)
{
    setup();
    e1_router_t r;
    e1_router_init(&r, &ctl);
    e1_state_t st;
    CHECK(r.bcast_due == 1);
    CHECK(e1_router_state_due(&r, &st) == 1); /* never sent */
    e1_router_state_sent(&r, &st);
    CHECK(e1_router_state_due(&r, &st) == 0);

    e1_cmd_t c = {E1_CMD_PAGE, 1, {3}};
    r.bcast_due = 0;
    CHECK(e1_router_cmd(&r, &c) == E1_OK);
    CHECK(ctl.page == 3 && r.bcast_due == 1);
    CHECK(e1_router_state_due(&r, &st) == 1 && st.page == 3);
    e1_router_state_sent(&r, &st);
    r.bcast_due = 0;
    CHECK(e1_router_cmd(&r, &c) == E1_OK); /* same page: no broadcast, no state */
    CHECK(r.bcast_due == 0 && e1_router_state_due(&r, &st) == 0);

    e1_cmd_t req = {E1_CMD_STATE_REQ, 0, {0}};
    CHECK(e1_router_cmd(&r, &req) == E1_OK && e1_router_state_due(&r, &st) == 1);
    /* state_ask: a page change sends no STATE; asking still does */
    e1_router_state_sent(&r, &st);
    scene.state_ask = 1;
    e1_cmd_t c5 = {E1_CMD_PAGE, 1, {5}};
    CHECK(e1_router_cmd(&r, &c5) == E1_OK && ctl.page == 5 && e1_router_state_due(&r, &st) == 0);
    CHECK(e1_router_cmd(&r, &req) == E1_OK && e1_router_state_due(&r, &st) == 1 && st.page == 5);
    e1_router_state_sent(&r, &st);
    scene.state_ask = 0;
    CHECK(e1_router_cmd(&r, &c) == E1_OK && e1_router_state_due(&r, &st) == 1 && st.page == 3);
    e1_router_state_sent(&r, &st);
    r.edits = 9; /* an edit on the E16: STATE says so */
    CHECK(e1_router_state_due(&r, &st) == 1 && st.edits == 9);
    e1_router_state_sent(&r, &st);

    e1_cmd_t lab = {E1_CMD_LABEL, 8, {2, 'g', 'r', 'a', 'v', 'i', 't', 'y'}};
    CHECK(e1_router_cmd(&r, &lab) == E1_OK);
    CHECK(memcmp(scene.ctl[3 * 16 + 2].label, "gravity\0\0\0", 10) == 0 && r.edited);
    e1_cmd_t col = {E1_CMD_COLOUR, 4, {2, 127, 64, 0}};
    CHECK(e1_router_cmd(&r, &col) == E1_OK);
    CHECK(scene.ctl[3 * 16 + 2].rgb[0] == 255 && scene.ctl[3 * 16 + 2].rgb[1] == 129 &&
          scene.ctl[3 * 16 + 2].rgb[2] == 0);
    e1_cmd_t cap = {E1_CMD_CAPTURE, 1, {1}};
    CHECK(e1_router_cmd(&r, &cap) == E1_ERR_NOT_YET); /* no looper attached */
    e1_cmd_t sc1 = {E1_CMD_SCENE, 1, {1}}, sc0 = {E1_CMD_SCENE, 1, {0}};
    CHECK(e1_router_cmd(&r, &sc1) == E1_ERR_NOT_YET);
    CHECK(e1_router_cmd(&r, &sc0) == E1_OK);
}

static void test_uroboros(void)
{
    scene = e1_scene_uroboros;
    CHECK(e1_scene_sanitize(&scene) == 0);
    e1_ctl_init(&ctl, &scene);
    e1_out_init(&out, 0);
    sink_clear(&sink);
    CHECK(scene.tx_page == 1 && scene.bcast_ports == E1_PORT_ALL);
    CHECK(e1_ctl_accel(&scene, 0) == E1_ACC_ACC0); /* scene accel 3 = Acc0 */
    /* mixer (page 5) knob 13 = ch 1 CC14 16/48 = page 1 knob 16 */
    const e1_dest_t *mx = &scene.ctl[4 * 16 + 12].dest[0], *v1 = &scene.ctl[0 * 16 + 15].dest[0];
    CHECK(mx->type == E1_T_CC14 && v1->type == E1_T_CC14);
    CHECK(e1_dest_channel(&scene, 4 * 16 + 12, 0) == 0 && e1_dest_channel(&scene, 15, 0) == 0);
    CHECK(mx->number == v1->number && mx->number2 == v1->number2);
    int linked = 0;
    for (int t = ctl.link_next[15 * 2]; t != 15 * 2; t = ctl.link_next[t])
        linked |= t == (4 * 16 + 12) * 2;
    CHECK(linked);
    /* a turn on page 1 knob 16 goes out on every port (page output ALL) */
    e1_ctl_turn(&ctl, 15, 1, 100);
    e1_out_service(&out, &ctl, 200, sink_write, &sink);
    CHECK(sink.len[0] == 6 && sink.len[1] == 6 && sink.len[2] == 6);
    CHECK(sink.buf[2][0] == 0xB0 && sink.buf[2][1] == v1->number && sink.buf[2][2] == 1 &&
          sink.buf[2][4] == v1->number2 && sink.buf[2][5] == 0);
    CHECK(e1_pos_to_out(mx, ctl.pos[(4 * 16 + 12) * 2]) == 128);
    /* PC on channel 16 picks the page (0-based program = page index) */
    CHECK(scene.pc_channel == 16);
    const uint8_t pc4[] = {0xCF, 4}, pc_ch1[] = {0xC0, 5};
    CHECK(e1_ctl_midi_in(&ctl, pc4, 2) & E1_EV_PAGE);
    CHECK(ctl.page == 4);
    CHECK(e1_ctl_midi_in(&ctl, pc_ch1, 2) == 0 && ctl.page == 4);
    printf("uroboros: page 1 knob 16 -> CC%d (MSB) / CC%d (LSB), linked to mixer knob 13\n",
           v1->number, v1->number2);
}

static void test_value_text(void)
{
    char b[E1_VALUE_LEN];
    e1_dest_t d = {E1_T_CC14, 0, 0, 1, 33, E1_DISP_100, 0, 16383, 0};
    CHECK(e1_value_text(&d, 0, b) == 1 && strcmp(b, "0") == 0);
    CHECK(e1_value_text(&d, E1_VMAX, b) == 3 && strcmp(b, "100") == 0);
    d.dflags = E1_DF_BIPOLAR; /* 0-100 bipolar: -50..+50 */
    e1_value_text(&d, 0, b);
    CHECK(strcmp(b, "-50") == 0);
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "+50") == 0);
    e1_value_text(&d, E1_VMAX / 2, b);
    CHECK(strcmp(b, "0") == 0);
    /* custom: -12.0 .. +12.0 dB */
    d.display = E1_DISP_CUSTOM;
    d.dflags = 0;
    d.disp_lo = -120;
    d.disp_hi = 120;
    d.disp_dec = 1;
    memcpy(d.unit, "dB", 2);
    e1_value_text(&d, 0, b);
    CHECK(strcmp(b, "-12.0dB") == 0);
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "+12.0dB") == 0);
    e1_value_text(&d, E1_VMAX / 2, b);
    CHECK(strcmp(b, "0.0dB") == 0);
    d.disp_lo = 20; /* 20 .. 20000 Hz, no decimals, full unit */
    d.disp_hi = 20000;
    d.disp_dec = 0;
    memcpy(d.unit, "kHz", 3);
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "20000kHz") == 0);
    d.disp_lo = -32768; /* the widest */
    d.disp_hi = 32767;
    d.disp_dec = 3;
    CHECK(e1_value_text(&d, 0, b) < E1_VALUE_LEN && strcmp(b, "-32.768kHz") == 0);
    d.disp_lo = 100; /* lo > hi counts down */
    d.disp_hi = 0;
    d.disp_dec = 2;
    memset(d.unit, 0, 3);
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "0.00") == 0);
    e1_value_text(&d, 0, b);
    CHECK(strcmp(b, "1.00") == 0);
    d.display = E1_DISP_127;
    d.dflags = E1_DF_BIPOLAR;
    e1_value_text(&d, 0, b);
    CHECK(strcmp(b, "-64") == 0);
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "+63") == 0);
    e1_value_text(&d, e1_out_to_pos(&(e1_dest_t){E1_T_CC7, 0, 0, 0, 0, 0, 0, 127, 0}, 64), b);
    CHECK(strcmp(b, "0") == 0);
    d.display = E1_DISP_9999;
    d.dflags = 0;
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "9999") == 0);
    d.display = E1_DISP_ONOFF;
    e1_value_text(&d, 100, b);
    CHECK(strcmp(b, "off") == 0);
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "on") == 0);
    d.display = E1_DISP_RAW;
    d.min = 1000;
    d.max = 2000;
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "2000") == 0);
    d.display = E1_DISP_127;
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "127") == 0);
}

/* Live dB: the CC sent, as Live's volume fader shows it. The points are
 * Live's (its M4L.api.dB2Value patch): fader 0-1 -> dB. */
static void test_livedb(void)
{
    static const struct { double fader; int db10; } live[] = {
        {1.0, 60}, {0.85, 0}, {0.6, -100}, {0.4, -180}, {0.36, -200}, {0.3025, -240}, {0.258, -280},
        {0.187188, -360}, {0.10375, -480}, {0.034894, -600}, {0.021522, -630},
    };
    for (size_t i = 0; i < sizeof live / sizeof live[0]; i++) {
        int v = e1_livedb(E1_T_CC14, (uint16_t)(live[i].fader * 16383 + 0.5));
        CHECK(v >= live[i].db10 - 1 && v <= live[i].db10 + 1);
    }
    CHECK(e1_livedb(E1_T_CC14, 0) == -700 && e1_livedb(E1_T_CC14, 16383) == 60 && e1_livedb(E1_T_CC14, 13926) == 0);
    CHECK(e1_livedb(E1_T_CC7, 0) == -700 && e1_livedb(E1_T_CC7, 127) == 60 && e1_livedb(E1_T_CC7, 108) == 0);
    int up = 1, back = 1;
    for (int o = 1; o <= 16383; o++)
        up &= e1_livedb(E1_T_CC14, (uint16_t)o) >= e1_livedb(E1_T_CC14, (uint16_t)(o - 1));
    CHECK(up);
    /* dB -> CC: every tenth comes back in 14 bits, every CC in 7 */
    for (int t = -699; t <= 60; t++)
        back &= e1_livedb(E1_T_CC14, e1_livedb_out(E1_T_CC14, t)) == t;
    CHECK(back);
    for (int o = 0; o <= 127; o++)
        back &= e1_livedb_out(E1_T_CC7, e1_livedb(E1_T_CC7, (uint16_t)o)) == o;
    CHECK(back);
    CHECK(e1_livedb_out(E1_T_CC14, -700) == 0 && e1_livedb_out(E1_T_CC14, -9999) == 0 && e1_livedb_out(E1_T_CC14, 999) == 16383);
    CHECK(e1_livedb_out(E1_T_CC14, 0) == 13926 && e1_livedb_out(E1_T_CC7, 0) == 108 && e1_livedb_out(E1_T_CC7, 60) == 127);

    /* a knob from -36 to 0 dB: what its CC reads in Live, not its position */
    char b[E1_VALUE_LEN];
    e1_dest_t d = {E1_T_CC14, 0, 0, 1, 33, E1_DISP_LIVEDB, 0, 0, 0};
    d.min = e1_livedb_out(E1_T_CC14, -360);
    d.max = e1_livedb_out(E1_T_CC14, 0);
    CHECK(e1_value_text(&d, 0, b) == 7 && strcmp(b, "-36.0dB") == 0);
    CHECK(e1_value_text(&d, E1_VMAX, b) == 5 && strcmp(b, "0.0dB") == 0);
    e1_value_text(&d, E1_VMAX / 2 + 1, b); /* fader 0.5186 */
    CHECK(strcmp(b, "-13.3dB") == 0);
    d.min = 0; /* the whole fader: -inf only at CC 0 */
    d.max = 16383;
    CHECK(e1_value_text(&d, 0, b) == 4 && strcmp(b, "-inf") == 0);
    e1_value_text(&d, 1, b);
    CHECK(strcmp(b, "-70.0dB") == 0);
    d.dflags = E1_DF_BIPOLAR; /* only the ring */
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "+6.0dB") == 0);
    d.dflags = 0;
    d.min = 16383; /* upside down */
    d.max = 0;
    e1_value_text(&d, 0, b);
    CHECK(strcmp(b, "+6.0dB") == 0);
    e1_value_text(&d, E1_VMAX, b);
    CHECK(strcmp(b, "-inf") == 0);
    d.type = E1_T_CC7; /* 7 bits: the CC's own value, in steps */
    d.min = 0;
    d.max = 127;
    e1_value_text(&d, e1_out_to_pos(&d, 107), b);
    CHECK(strcmp(b, "-0.3dB") == 0);
}

/* A scene with every field away from its default. */
static void varied_scene(e1_scene_t *s)
{
    e1_scene_default(s);
    memcpy(s->title, "varied ok!", 10);
    s->accel = E1_ACC_LSP4;
    s->tx_entry = 1;
    s->tx_preset = 1;
    s->pc_channel = 16;
    s->bcast_ports = E1_PORT_USB | E1_PORT_TRS2;
    s->led_level = 33;
    s->bg_level = 100;
    s->loop_mode = E1_LM_FIXED;
    s->loop_quant = E1_LQ_PHRASE;
    s->loop_len = 64;
    s->loop_odub = 1;
    s->loop_stime = 100;
    s->loop_smode = E1_SM_TAIL;
    s->bpm_x10 = 1755;
    s->ssaver = 33;
    for (int p = 0; p < E1_PAGES; p++) {
        s->page[p].channel = (uint8_t)(16 - p);
        s->page[p].ports = (uint8_t)(1 + p % 7);
        s->page[p].rnd_amt = (uint8_t)(1 + p * 17);
        s->page[p].rnd_glide = (uint8_t)(p * 4);
        s->page[p].anc_ramp = (uint8_t)(50 - p * 3);
    }
    for (int c = 0; c < E1_CONTROLS; c++) {
        e1_control_t *k = &s->ctl[c];
        k->push = (uint8_t)(c % 3);
        k->accel = (uint8_t)(c % E1_ACC_COUNT);
        k->flags = (uint8_t)(c & 3);
        if (c % 7 == 0 && k->push != E1_PUSH_SWAP)
            k->special = (uint8_t)(1 + (c / 7) % 2);
        else if (c % 11 == 5)
            k->push = E1_PUSH_NEXT;
        else if (c % 13 == 6)
            k->push = (uint8_t)(E1_PUSH_CC_MOM + (c / 13) % 2);
        k->push_cc = (uint8_t)((c * 3) % 128);
        k->push_route = E1_ROUTE(c % 17, (c / 3) % 8);
        k->dest[0].ramp = (uint8_t)(c % (E1_RAMP_MAX + 2));
        k->rgb[0] = (uint8_t)c;
        k->rgb[1] = (uint8_t)(255 - c);
        k->rgb[2] = (uint8_t)(c * 7);
        if (c & 1)
            memcpy(k->label, "full_lbl_Z", 10); /* no NUL: all 10 used */
        if (c % 4 == 1)
            memcpy(k->label2, c % 8 == 1 ? "second" : "2nd_lbl_10", c % 8 == 1 ? 6 : 10);
        if (c % 5 == 2) /* short labels: "cut", or all 5 used (no NUL) */
            memcpy(k->abbr, c % 10 == 2 ? "cut" : "ABCDE", c % 10 == 2 ? 3 : 5);
        if (c % 4 == 1) /* Dest 2's short labels (format 6) */
            memcpy(k->abbr2, c % 8 == 1 ? "sec" : "VWXYZ", c % 8 == 1 ? 3 : 5);
        for (int d = 0; d < 2; d++) {
            e1_dest_t *x = &k->dest[d];
            x->type = (uint8_t)((c + d) % E1_T_COUNT);
            x->channel = (uint8_t)((c + d) % 17);
            x->ports = (uint8_t)(c % 8);
            x->number = (uint8_t)(c % 128);
            x->number2 = (uint8_t)((c + 32) % 128);
            x->display = (uint8_t)(c % E1_DISP_COUNT);
            uint16_t top = e1_type_max(x->type);
            x->min = (uint16_t)(c * 3 % (top + 1));
            x->max = (uint16_t)(top - c % 5);
            x->anchor = (uint16_t)(c * 11 % (top + 1));
            x->dflags = (uint8_t)((c + d) & 1);
            x->disp_dec = (uint8_t)(c % 4);
            x->disp_lo = (int16_t)(-c * 171);
            x->disp_hi = (int16_t)(c * 170 - 1000);
            if (c % 3 == 0)
                memcpy(x->unit, c % 2 ? "ms" : "kHz", c % 2 ? 2 : 3);
        }
    }
}


static e1_scene_t scene2;
static uint8_t blob[E1_BLOB_SIZE], blob2[E1_BLOB_SIZE], file[E1_FILE_SIZE], v5[E1_BLOB_V5_SIZE];

/* A format 6 blob as formats 3-5 had it: 80-byte controls (no abbr2). */
static void to_v5(const uint8_t *b6, uint8_t *b5)
{
    memcpy(b5, b6, E1_BLOB_CTLS);
    for (int c = 0; c < E1_CONTROLS; c++)
        memcpy(b5 + E1_BLOB_CTLS + c * E1_BLOB_V5_CTL_SIZE, b6 + E1_BLOB_CTLS + c * E1_BLOB_CTL_SIZE,
               E1_BLOB_V5_CTL_SIZE);
}

static void test_store(void)
{
    CHECK(E1_BLOB_SIZE == 16544 && E1_BLOB_V5_SIZE == 15584 && E1_BLOB_V2_SIZE == 12512 && E1_BLOB_V1_SIZE == 9440);
    CHECK(e1_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u); /* the standard check value */
    varied_scene(&scene);
    CHECK(e1_scene_sanitize(&scene) == 0);
    e1_store_encode(&scene, blob);
    CHECK(e1_store_decode(blob, E1_BLOB_SIZE, E1_FMT_VERSION, &scene2) == 0);
    CHECK(memcmp(&scene, &scene2, sizeof scene) == 0);
    e1_store_encode(&scene2, blob2);
    CHECK(memcmp(blob, blob2, E1_BLOB_SIZE) == 0);
    /* any part of the blob, encoded alone, is the same bytes */
    memset(blob2, 0xEE, E1_BLOB_SIZE);
    e1_store_encode_part(&scene, 0, E1_BLOB_SIZE, blob2);
    CHECK(memcmp(blob, blob2, E1_BLOB_SIZE) == 0);
    int parts_ok = 1;
    for (uint32_t off = 0; off < E1_BLOB_SIZE; off++) {
        uint32_t len = off % 131u + 1u;
        if (len > E1_BLOB_SIZE - off)
            len = E1_BLOB_SIZE - off;
        uint8_t part[132];
        part[len] = 0x5A;
        e1_store_encode_part(&scene, off, len, part);
        parts_ok &= memcmp(part, blob + off, len) == 0 && part[len] == 0x5A;
    }
    CHECK(parts_ok);
    /* layout spot checks */
    CHECK(memcmp(blob, "varied ok!", 10) == 0 && blob[15] == 16 && blob[16] == 6 && blob[17] == 33 &&
          blob[18] == 100);
    CHECK(blob[19] == 2 && blob[20] == 2 && blob[21] == 64 && blob[22] == 1 && blob[23] == 100 &&
          blob[24] == 1 && blob[25] == (1755 & 255) && blob[26] == (1755 >> 8) && blob[27] == 33 && blob[28] == 0);
    CHECK(blob[E1_BLOB_PAGES + 3 * 16 + 12] == 52 && blob[E1_BLOB_PAGES + 3 * 16 + 13] == 12 &&
          blob[E1_BLOB_PAGES + 3 * 16 + 14] == 41 && blob[E1_BLOB_PAGES + 3 * 16 + 15] == 0);
    CHECK(blob[E1_BLOB_CTLS + 30 * E1_BLOB_CTL_SIZE + 45] == 30 && blob[E1_BLOB_CTLS + 30 * E1_BLOB_CTL_SIZE + 46] == 0);
    CHECK(blob[E1_BLOB_CTLS + 14 * E1_BLOB_CTL_SIZE + 74] == E1_SP_SNAP &&
          blob[E1_BLOB_CTLS + 21 * E1_BLOB_CTL_SIZE + 74] == E1_SP_RAND &&
          blob[E1_BLOB_CTLS + 7 * E1_BLOB_CTL_SIZE + 74] == 0 &&
          blob[E1_BLOB_CTLS + 3 * E1_BLOB_CTL_SIZE + 63] == 3);
    CHECK(memcmp(blob + E1_BLOB_CTLS + 2 * E1_BLOB_CTL_SIZE + 75, "cut\0\0", 5) == 0 &&
          memcmp(blob + E1_BLOB_CTLS + 7 * E1_BLOB_CTL_SIZE + 75, "ABCDE", 5) == 0 &&
          blob[E1_BLOB_CTLS + 3 * E1_BLOB_CTL_SIZE + 75] == 0);
    CHECK(memcmp(blob + E1_BLOB_CTLS + 1 * E1_BLOB_CTL_SIZE + 80, "sec\0\0", 5) == 0 &&
          memcmp(blob + E1_BLOB_CTLS + 5 * E1_BLOB_CTL_SIZE + 80, "VWXYZ", 5) == 0 &&
          blob[E1_BLOB_CTLS + 2 * E1_BLOB_CTL_SIZE + 80] == 0);
    /* format 5: 80-byte controls, no Dest 2 short labels; the wrong size refused */
    to_v5(blob, v5);
    CHECK(e1_store_decode(v5, E1_BLOB_V5_SIZE, E1_FMT_VERSION, &scene2) == E1_STORE_BAD_SIZE);
    CHECK(e1_store_decode(blob, E1_BLOB_SIZE, 5, &scene2) == E1_STORE_BAD_SIZE);
    CHECK(e1_store_decode(v5, E1_BLOB_V5_SIZE, 5, &scene2) == 0);
    {
        int none = 1;
        for (int c = 0; c < E1_CONTROLS; c++) {
            none &= scene2.ctl[c].abbr2[0] == 0;
            memcpy(scene2.ctl[c].abbr2, scene.ctl[c].abbr2, E1_ABBR_LEN);
        }
        CHECK(none && memcmp(&scene, &scene2, sizeof scene) == 0);
    }
    /* format 4: the same bytes without short labels (75-79 were reserved) */
    CHECK(e1_store_decode(v5, E1_BLOB_V5_SIZE, 4, &scene2) == 0);
    {
        int none = 1;
        for (int c = 0; c < E1_CONTROLS; c++) {
            none &= scene2.ctl[c].abbr[0] == 0;
            memcpy(scene2.ctl[c].abbr, scene.ctl[c].abbr, E1_ABBR_LEN);
            memcpy(scene2.ctl[c].abbr2, scene.ctl[c].abbr2, E1_ABBR_LEN);
        }
        CHECK(none && memcmp(&scene, &scene2, sizeof scene) == 0);
    }
    /* format 3: the same bytes read as before phase 6 (all in, no specials, defaults) */
    CHECK(e1_store_decode(v5, E1_BLOB_V5_SIZE, 3, &scene2) == 0);
    CHECK(scene2.ssaver == E1_SSAVER_DEFAULT && scene2.page[3].rnd_amt == 100 && scene2.page[3].rnd_glide == 0 &&
          scene2.ctl[3].flags == 0 && scene2.ctl[14].special == 0 && scene2.bpm_x10 == 1755);
    const uint8_t *k5 = blob + E1_BLOB_CTLS + 5 * E1_BLOB_CTL_SIZE;
    const e1_dest_t *x5 = &scene.ctl[5].dest[1];
    CHECK(k5[0] == scene.ctl[5].dest[0].type && k5[6] == (uint8_t)scene.ctl[5].dest[0].min &&
          k5[9] == (uint8_t)(scene.ctl[5].dest[0].max >> 8) && k5[58] == 5 && k5[61] == scene.ctl[5].push);
    CHECK(k5[24 + 12] == x5->dflags && k5[24 + 13] == x5->disp_dec &&
          (int16_t)(k5[24 + 14] | k5[24 + 15] << 8) == x5->disp_lo &&
          (int16_t)(k5[24 + 16] | k5[24 + 17] << 8) == x5->disp_hi);
    const uint8_t *k3 = blob + E1_BLOB_CTLS + 3 * E1_BLOB_CTL_SIZE;
    CHECK(memcmp(k3 + 18, "ms", 2) == 0 && memcmp(k3 + 48, "full_lbl_Z", 10) == 0);
    const uint8_t *k9 = blob + E1_BLOB_CTLS + 9 * E1_BLOB_CTL_SIZE;
    CHECK(memcmp(k9 + 64, "second\0\0\0\0", 10) == 0 && k9[74] == 0 && blob[14] == 0);
    /* uroboros survives */
    scene = e1_scene_uroboros;
    e1_store_encode(&scene, blob);
    CHECK(e1_store_decode(blob, E1_BLOB_SIZE, E1_FMT_VERSION, &scene2) == 0);
    CHECK(memcmp(&scene, &scene2, sizeof scene) == 0);
    /* format 2 converts: same scene (no label2) */
    static uint8_t v2[E1_BLOB_V2_SIZE];
    encode_v2(&scene, v2);
    CHECK(e1_store_decode(v2, E1_BLOB_V2_SIZE, 2, &scene2) == 0);
    CHECK(scene2.loop_len == 16 && scene2.bpm_x10 == 1200 && scene2.loop_stime == 0 && scene2.loop_mode == 0);
    scene2.loop_stime = scene.loop_stime;
    CHECK(memcmp(&scene, &scene2, sizeof scene) == 0);
    CHECK(e1_store_decode(v2, E1_BLOB_SIZE, 2, &scene2) == E1_STORE_BAD_SIZE);
    /* ... with an inverted CC14 pair and a bipolar anchor at min: fixed */
    e1_scene_t *old = &scene2; /* scratch */
    *old = scene;
    e1_dest_t *xd = &old->ctl[7].dest[0], *xb = &old->ctl[8].dest[1];
    *xd = (e1_dest_t){E1_T_CC14, 0, 0, 40, 8, E1_DISP_127, 0, 16383, 100};
    *xb = (e1_dest_t){E1_T_CC7, 0, 0, 5, 0, E1_DISP_100, 20, 120, 20, E1_DF_BIPOLAR};
    old->ctl[9].dest[0] = (e1_dest_t){E1_T_CC14, 0, 0, 40, 9, E1_DISP_127, 0, 16383, 0}; /* not a +32 pair */
    old->ctl[9].dest[1] = (e1_dest_t){E1_T_CC7, 0, 0, 40, 8, E1_DISP_127, 0, 127, 0};   /* not CC14 */
    encode_v2(old, v2);
    CHECK(e1_store_decode(v2, E1_BLOB_V2_SIZE, 2, old) == 0);
    CHECK(xd->number == 8 && xd->number2 == 40 && xd->anchor == 100);
    CHECK(xb->anchor == 70 && xb->min == 20 && xb->max == 120);
    CHECK(old->ctl[9].dest[0].number == 40 && old->ctl[9].dest[1].number == 40);
    /* format 1 converts: same scene, bipolar display -> flag, LED levels default */
    static uint8_t v1[E1_BLOB_V1_SIZE];
    encode_v1(&scene, v1);
    CHECK(e1_store_decode(v1, E1_BLOB_V1_SIZE, 1, &scene2) == 0);
    scene2.loop_stime = scene.loop_stime;
    CHECK(memcmp(&scene, &scene2, sizeof scene) == 0);
    CHECK(scene2.ctl[0].dest[0].dflags == 0 && scene2.led_level == E1_LED_DEFAULT);
    int bip = 0;
    for (int c = 0; c < E1_CONTROLS; c++)
        bip += scene2.ctl[c].dest[0].dflags & E1_DF_BIPOLAR;
    CHECK(bip > 0 && bip < E1_CONTROLS); /* uroboros has some */
    CHECK(e1_store_decode(v1, E1_BLOB_SIZE, 1, &scene2) == E1_STORE_BAD_SIZE);
    /* bad input: untouched scene */
    memcpy(&scene2, &scene, sizeof scene);
    CHECK(e1_store_decode(blob, E1_BLOB_SIZE - 1, 3, &scene2) == E1_STORE_BAD_SIZE);
    CHECK(e1_store_decode(blob, E1_BLOB_SIZE, 7, &scene2) == E1_STORE_BAD_FORMAT);
    CHECK(e1_store_decode(blob, E1_BLOB_SIZE, 0, &scene2) == E1_STORE_BAD_FORMAT);
    CHECK(memcmp(&scene, &scene2, sizeof scene) == 0);
    /* out-of-range fields are clamped, and counted */
    blob[E1_BLOB_CTLS + 5] = 99;                      /* dest display */
    blob[E1_BLOB_CTLS + 13] = 9;                      /* dest decimals */
    blob[E1_BLOB_CTLS + 18] = 0x80;                   /* unit char */
    blob[17] = 0;                                     /* LED level */
    blob[E1_BLOB_PAGES + 10] = 40;                    /* page channel */
    blob[E1_BLOB_CTLS + 2 * E1_BLOB_CTL_SIZE + 66] = 7; /* label2 char */
    blob[E1_BLOB_CTLS + 4 * E1_BLOB_CTL_SIZE + 76] = 'x'; /* short label: after its (empty) end */
    CHECK(e1_store_decode(blob, E1_BLOB_SIZE, E1_FMT_VERSION, &scene2) == 7);
    CHECK(scene2.ctl[2].label2[2] == 0 && scene2.ctl[4].abbr[1] == 0); /* junk after the (empty) label's end */

    /* files */
    e1_store_encode(&scene, file + E1_FILE_HDR);
    e1_file_seal(file, 41);
    uint32_t seq = 0, fmt = 0;
    CHECK(e1_file_check(file, E1_FILE_SIZE, &seq, &fmt) == E1_STORE_OK && seq == 41 && fmt == E1_FMT_VERSION);
    CHECK(memcmp(file, "E1SC", 4) == 0 && file[6] == 20);
    CHECK(e1_file_check(file, E1_FILE_SIZE - 1, &seq, &fmt) == E1_STORE_BAD_SIZE);
    CHECK(e1_file_check(file, 10, &seq, &fmt) == E1_STORE_BAD_SIZE);
    file[E1_FILE_HDR + 500] ^= 1;
    CHECK(e1_file_check(file, E1_FILE_SIZE, &seq, &fmt) == E1_STORE_BAD_CRC);
    file[E1_FILE_HDR + 500] ^= 1;
    file[0] = 'X';
    CHECK(e1_file_check(file, E1_FILE_SIZE, &seq, &fmt) == E1_STORE_BAD_MAGIC);
    file[0] = 'E';

    /* the pair */
    e1_pair_t p = {{0, 0}, {0, 0}};
    CHECK(e1_pair_newest(&p) == -1);
    CHECK(e1_pair_target(&p, &seq) == 0 && seq == 1);
    e1_pair_written(&p, 0, 1);
    CHECK(e1_pair_newest(&p) == 0 && e1_pair_target(&p, &seq) == 1 && seq == 2);
    e1_pair_written(&p, 1, 2);
    CHECK(e1_pair_newest(&p) == 1 && e1_pair_target(&p, &seq) == 0 && seq == 3);
    p.valid[1] = 0; /* the newer one broke (torn write): 0 loads, 1 is rewritten */
    CHECK(e1_pair_newest(&p) == 0 && e1_pair_target(&p, &seq) == 1 && seq == 2);
    e1_pair_t w = {{1, 1}, {0xFFFFFFFFu, 0}}; /* seq wrapped */
    CHECK(e1_pair_newest(&w) == 1);
}

static void test_pack7(void)
{
    uint8_t raw[300], enc[400], dec[300];
    for (int i = 0; i < 300; i++)
        raw[i] = (uint8_t)(i * 37 + 11);
    for (int n = 0; n <= 300; n += 1) {
        int k = e1_pack7(raw, n, enc, sizeof enc);
        CHECK(k == n + (n + 6) / 7);
        for (int i = 0; i < k; i++)
            CHECK(enc[i] < 128);
        CHECK(e1_unpack7(enc, k, dec, sizeof dec) == n);
        CHECK(memcmp(raw, dec, (size_t)n) == 0);
        if (n > 250)
            n += 20;
    }
    const uint8_t r7[] = {0x80, 0x01, 0xFF};
    CHECK(e1_pack7(r7, 3, enc, 4) == 4 && enc[0] == 0x05 && enc[1] == 0 && enc[2] == 1 && enc[3] == 0x7F);
    CHECK(e1_pack7(r7, 3, enc, 3) == -1);
    const uint8_t lone[] = {0x01};
    CHECK(e1_unpack7(lone, 1, dec, 10) == -1);
}

/* An editor round trip through the real parser, as the device sees it. */
static uint8_t ebuf[E1_FILE_SIZE];

static int ed_send(e1_editor_t *ed, uint8_t cmd, const uint8_t *raw, int n, uint8_t *reply)
{
    uint8_t msg[300];
    int k = e1_proto_packed(msg, sizeof msg, cmd, raw, n);
    CHECK(k > 0 && k <= 256); /* fits the launcher's SysEx limit */
    e1_cmd_t c;
    CHECK(e1_proto_parse(msg, k, &c) == 1);
    return e1_editor_handle(ed, &c, reply, E1_PROTO_MAX);
}

static int is_ack(const uint8_t *r, int n, uint8_t cmd, uint8_t err)
{
    return n == 8 && r[4] == E1_CMD_ACK && r[5] == cmd && r[6] == err;
}

static void test_editor(void)
{
    e1_editor_t ed;
    uint8_t reply[E1_PROTO_MAX], raw[200];
    scene = e1_scene_uroboros;
    e1_editor_init(&ed, &scene, ebuf);
    ed.unsaved = 1;

    int n = ed_send(&ed, E1_CMD_HELLO, 0, 0, reply);
    CHECK(n > 0 && reply[4] == E1_CMD_HELLO);
    CHECK(e1_unpack7(reply + 5, n - 6, raw, sizeof raw) == 19);
    CHECK(raw[0] == 1 && raw[1] == E1_FMT_VERSION && (raw[3] | raw[4] << 8) == E1_BLOB_SIZE && raw[5] == 12 &&
          raw[6] == 16 && raw[7] == 10 && raw[9] == 1 && memcmp(raw + 10, "compagnon", 9) == 0);

    /* read the whole blob in chunks */
    e1_store_encode(&scene, blob);
    for (int off = 0; off < E1_BLOB_SIZE; off += E1_PROTO_CHUNK) {
        int len = E1_BLOB_SIZE - off < E1_PROTO_CHUNK ? E1_BLOB_SIZE - off : E1_PROTO_CHUNK;
        uint8_t q[3] = {(uint8_t)off, (uint8_t)(off >> 8), (uint8_t)len};
        n = ed_send(&ed, E1_CMD_READ, q, 3, reply);
        CHECK(n > 0 && n <= E1_PROTO_MAX && reply[4] == E1_CMD_READ);
        int got = e1_unpack7(reply + 5, n - 6, raw, sizeof raw);
        CHECK(got == 2 + len && raw[0] == q[0] && raw[1] == q[1]);
        CHECK(memcmp(raw + 2, blob + off, (size_t)len) == 0);
    }
    uint8_t badq[3] = {(uint8_t)(E1_BLOB_SIZE - 40), (uint8_t)((E1_BLOB_SIZE - 40) >> 8), 128}; /* past the end */
    n = ed_send(&ed, E1_CMD_READ, badq, 3, reply);
    CHECK(is_ack(reply, n, E1_CMD_READ, E1_ERR_BAD_ARG));

    /* COMMIT with nothing staged */
    n = ed_send(&ed, E1_CMD_COMMIT, 0, 0, reply);
    CHECK(is_ack(reply, n, E1_CMD_COMMIT, E1_ERR_NOT_STAGED));

    /* write a changed scene: all but the last chunk, then commit -> not staged */
    memcpy(&scene2, &scene, sizeof scene);
    memcpy(scene2.ctl[17].label, "gravity", 7);
    scene2.pc_channel = 9;
    e1_store_encode(&scene2, blob2);
    for (int off = 0; off < E1_BLOB_SIZE; off += E1_PROTO_CHUNK) {
        int len = E1_BLOB_SIZE - off < E1_PROTO_CHUNK ? E1_BLOB_SIZE - off : E1_PROTO_CHUNK;
        if (off + len == E1_BLOB_SIZE)
            break;
        raw[0] = (uint8_t)off;
        raw[1] = (uint8_t)(off >> 8);
        memcpy(raw + 2, blob2 + off, (size_t)len);
        n = ed_send(&ed, E1_CMD_WRITE, raw, 2 + len, reply);
        CHECK(is_ack(reply, n, E1_CMD_WRITE, E1_OK));
    }
    n = ed_send(&ed, E1_CMD_COMMIT, 0, 0, reply);
    CHECK(is_ack(reply, n, E1_CMD_COMMIT, E1_ERR_NOT_STAGED));
    CHECK(scene.pc_channel == 16); /* untouched */
    /* misaligned / wrong-length writes */
    raw[0] = 5;
    raw[1] = 0;
    n = ed_send(&ed, E1_CMD_WRITE, raw, 2 + 128, reply);
    CHECK(is_ack(reply, n, E1_CMD_WRITE, E1_ERR_BAD_ARG));
    raw[0] = 0;
    n = ed_send(&ed, E1_CMD_WRITE, raw, 2 + 100, reply);
    CHECK(is_ack(reply, n, E1_CMD_WRITE, E1_ERR_BAD_ARG));
    /* the last chunk, then commit */
    int last = (E1_BLOB_SIZE - 1) / E1_PROTO_CHUNK * E1_PROTO_CHUNK;
    raw[0] = (uint8_t)last;
    raw[1] = (uint8_t)(last >> 8);
    memcpy(raw + 2, blob2 + last, (size_t)(E1_BLOB_SIZE - last));
    n = ed_send(&ed, E1_CMD_WRITE, raw, 2 + E1_BLOB_SIZE - last, reply);
    CHECK(is_ack(reply, n, E1_CMD_WRITE, E1_OK));
    n = ed_send(&ed, E1_CMD_COMMIT, 0, 0, reply);
    CHECK(n == 0 && ed.committed);
    CHECK(scene.pc_channel == 9 && memcmp(scene.ctl[17].label, "gravity", 7) == 0);
    CHECK(memcmp(&scene, &scene2, sizeof scene) == 0);
    /* a second commit: nothing staged any more */
    ed.committed = 0;
    n = ed_send(&ed, E1_CMD_COMMIT, 0, 0, reply);
    CHECK(is_ack(reply, n, E1_CMD_COMMIT, E1_ERR_NOT_STAGED));
    /* a READ cancels staging, and never touches the buffer (it may be loop memory) */
    raw[0] = 0;
    raw[1] = 0;
    memcpy(raw + 2, blob2, 128);
    ed_send(&ed, E1_CMD_WRITE, raw, 130, reply);
    uint8_t q0[3] = {0, 0, 16};
    memset(ebuf, 0xA5, sizeof ebuf);
    ed_send(&ed, E1_CMD_READ, q0, 3, reply);
    CHECK(ed.state == E1_BUF_STALE);
    for (int off = 0; off < E1_BLOB_SIZE; off += E1_PROTO_CHUNK) {
        int len = E1_BLOB_SIZE - off < E1_PROTO_CHUNK ? E1_BLOB_SIZE - off : E1_PROTO_CHUNK;
        uint8_t q[3] = {(uint8_t)off, (uint8_t)(off >> 8), (uint8_t)len};
        n = ed_send(&ed, E1_CMD_READ, q, 3, reply);
        CHECK(e1_unpack7(reply + 5, n - 6, raw, sizeof raw) == 2 + len && memcmp(raw + 2, blob2 + off, (size_t)len) == 0);
    }
    int untouched = 1;
    for (unsigned i = 0; i < sizeof ebuf; i++)
        untouched &= ebuf[i] == 0xA5;
    CHECK(untouched);
    /* a Send that stopped half way, dropped */
    raw[0] = 0;
    raw[1] = 0;
    memcpy(raw + 2, blob2, 128);
    ed_send(&ed, E1_CMD_WRITE, raw, 130, reply);
    CHECK(ed.state == E1_BUF_STAGING);
    e1_editor_drop(&ed);
    CHECK(ed.state == E1_BUF_STALE);
    /* the encode for a save leaves the buffer a valid file once sealed */
    e1_editor_encode(&ed);
    e1_file_seal(ebuf, 7);
    uint32_t seq, fmt;
    CHECK(e1_file_check(ebuf, E1_FILE_SIZE, &seq, &fmt) == 0 && seq == 7);
    /* a label from TD makes the buffer stale */
    e1_editor_scene_changed(&ed);
    CHECK(ed.state == E1_BUF_STALE);
}

static void test_sanitize(void)
{
    e1_scene_default(&scene);
    CHECK(e1_scene_sanitize(&scene) == 0);
    scene.ctl[5].dest[0].type = 9;
    scene.ctl[5].dest[0].max = 20000;
    scene.ctl[5].label[2] = 1;
    scene.page[3].channel = 0;
    scene.accel = E1_ACC_SCENE;
    CHECK(e1_scene_sanitize(&scene) == 5);
    CHECK(e1_scene_sanitize(&scene) == 0);
}

/* ---- the clock ---- */

static void test_clock(void)
{
    e1_clock_t k;
    CHECK(e1_clock_step_for(1200, 50) == 20 && e1_clock_step_for(400, 50) == 6 &&
          e1_clock_step_for(3000, 50) == 48 && e1_clock_step_for(1200, 100) == 10);
    CHECK(e1_clock_ms_to_clocks(1000, 1200) == 960 && e1_clock_ms_to_clocks(250, 1200) == 240);
    /* internal, 120 BPM = 960 clocks a second, in 1 ms passes */
    e1_clock_init(&k, 0, 1200);
    CHECK(!k.ext && k.running && k.pos == 0 && k.bpm_x10 == 1200);
    uint32_t t = 0;
    for (int i = 0; i < 1000; i++)
        e1_clock_tick(&k, t += 1000, 1200);
    CHECK(k.pos == 960);
    /* odd tempo, odd passes: no drift (2.996 s at 133.3 BPM = 3194.9 clocks) */
    e1_clock_init(&k, 0, 1333);
    t = 0;
    for (int i = 0; i < 428; i++)
        e1_clock_tick(&k, t += 7000, 1333);
    CHECK(k.pos == 3194);
    /* external at 100 BPM: a tick every 25 ms */
    const uint8_t f8 = 0xF8, fa = 0xFA, fb = 0xFB, fc = 0xFC, spp[3] = {0xF2, 16, 0};
    e1_clock_init(&k, 0, 1200);
    t = 0;
    e1_clock_tick(&k, t += 1000, 1200);
    CHECK(e1_clock_midi(&k, t, &fa, 1) == 1 && k.pos == 0 && k.jumps == 1);
    for (int i = 0; i < 96; i++) {
        t += 25000;
        e1_clock_midi(&k, t, &f8, 1);
        e1_clock_tick(&k, t, 1200);
    }
    CHECK(k.ext && k.running && k.pos == 95 * 20);
    CHECK(k.bpm_x10 == 1000);
    e1_clock_tick(&k, t + 12500, 1200); /* halfway to the next tick */
    CHECK(k.pos == 95 * 20 + 10);
    e1_clock_tick(&k, t + 40000, 1200); /* late tick: never past it */
    CHECK(k.pos == 95 * 20 + 19);
    t += 25000;
    e1_clock_midi(&k, t, &f8, 1);
    CHECK(k.pos == 96 * 20);
    /* Stop: 0, held while ticks go on */
    e1_clock_midi(&k, t, &fc, 1);
    CHECK(k.pos == 0 && !k.running && k.jumps == 3);
    for (int i = 0; i < 10; i++) {
        t += 25000;
        e1_clock_midi(&k, t, &f8, 1);
        e1_clock_tick(&k, t, 1200);
    }
    CHECK(k.pos == 0 && k.ext);
    /* Song Position (1 bar) + Continue: the next tick is that bar */
    e1_clock_midi(&k, t, spp, 3);
    e1_clock_midi(&k, t, &fb, 1);
    CHECK(k.pos == 1920);
    t += 25000;
    e1_clock_midi(&k, t, &f8, 1);
    CHECK(k.pos == 1920 && k.running);
    t += 25000;
    e1_clock_midi(&k, t, &f8, 1);
    CHECK(k.pos == 1940);
    /* the clock stops: internal takes over from there after 500 ms */
    e1_clock_tick(&k, t + 499000, 1200);
    CHECK(k.ext && k.pos == 1959);
    e1_clock_tick(&k, t + 500000, 1200);
    CHECK(!k.ext && k.running && k.pos == 1959);
    e1_clock_tick(&k, t + 1500000, 1200);
    CHECK(k.pos == 1959 + 960);
    CHECK(e1_clock_midi(&k, t, (const uint8_t *)"\x90\x40\x40", 3) == 0);
}

/* ---- the looper ---- */

static e1_clock_t clk;
static e1_looper_t lp;
static uint32_t lms;

static void lsetup(uint8_t mode)
{
    setup();
    scene.loop_mode = mode;
    scene.loop_stime = 0;
    e1_clock_init(&clk, 0, scene.bpm_x10);
    lms = 0;
    e1_loop_init(&lp, &ctl, &clk, 0);
}

static void lstep(void)
{
    lms++;
    e1_clock_tick(&clk, lms * 1000u, scene.bpm_x10);
    e1_loop_service(&lp, lms);
}

static void run_to(uint32_t ms)
{
    while (lms < ms)
        lstep();
}

/* the hand puts knob enc (page 0) at pos */
static void hand(int enc, uint16_t pos)
{
    e1_ctl_set_pos(&ctl, enc, 0, pos);
    e1_loop_turned(&lp, enc, 0);
}

static uint16_t sample_k(const e1_track_t *t, uint32_t k)
{
    uint32_t j = t->skip + (k + t->ofs) % t->n, b = j / E1_LOOP_BLOCK;
    uint16_t blk = t->head;
    while (b--)
        blk = lp.next[blk];
    return e1_loop_block(&lp, blk)[j % E1_LOOP_BLOCK];
}

static void test_loop_nosync(void)
{
    lsetup(E1_LM_NOSYNC);
    CHECK(lp.playing && !lp.capture && e1_loop_free_s(&lp) == 184);
    /* not armed: a turn is just a turn */
    run_to(50);
    hand(0, 500);
    CHECK(e1_loop_used(&lp) == 0 && e1_loop_tap(&lp, 0, 0) == 0);
    e1_loop_capture(&lp, 1);
    run_to(100);
    hand(0, 0); /* starts: sample 0 = 0 */
    const e1_track_t *t = e1_loop_track(&lp, 0);
    CHECK(t && t->state == E1_TR_REC && t->n == 1 && e1_loop_busy(&lp) == 1);
    while (lms < 1100) {
        lms++;
        hand(0, (uint16_t)((lms - 100) * 10)); /* a 1 s ramp, 0 -> 10000 */
        e1_clock_tick(&clk, lms * 1000u, 1200);
        e1_loop_service(&lp, lms);
    }
    CHECK(e1_loop_tap(&lp, 0, 0) == 1); /* ends it */
    CHECK(t->state == E1_TR_LOOP && t->n == 51 && t->len == 1020 && t->first == 0 && t->last == 10000);
    CHECK(sample_k(t, 25) == 5000 && e1_loop_busy(&lp) == 0 && e1_loop_used(&lp) == 1);
    run_to(1101);
    CHECK(ctl.pos[0] == 10); /* back to the start, phase 1 ms */
    run_to(1610);
    CHECK(ctl.pos[0] == 5100 && e1_loop_progress(&lp, t) == 128);
    CHECK(e1_bit(ctl.dirty, 0)); /* sent like a turn */
    e1_loop_play(&lp, 0);
    run_to(1700);
    CHECK(ctl.pos[0] == 5100); /* stopped: held */
    e1_loop_play(&lp, 2);
    run_to(1701);
    CHECK(lp.playing && ctl.pos[0] == 5110); /* No Sync: carries on where it stopped */
    run_to(2200);
    CHECK(ctl.pos[0] == 10000); /* phase 1010 (90 ms paused) */
    run_to(2211);
    CHECK(ctl.pos[0] == 10); /* wrapped */
    /* turning while armed re-records; while not armed erases */
    e1_loop_capture(&lp, 0);
    hand(0, 777);
    CHECK(e1_loop_used(&lp) == 0 && e1_loop_free_s(&lp) == 184);
    run_to(2300);
    CHECK(ctl.pos[0] == 777);
    /* capture off ends every recording */
    e1_loop_capture(&lp, 1);
    hand(1, 100);
    hand(2, 200);
    run_to(2400);
    CHECK(e1_loop_busy(&lp) == 2);
    e1_loop_capture(&lp, 2);
    CHECK(!lp.capture && e1_loop_busy(&lp) == 0 && e1_loop_used(&lp) == 2);
    CHECK(e1_loop_track(&lp, 2)->state == E1_TR_LOOP && e1_loop_track(&lp, 2)->n == 6);
    e1_loop_clear(&lp, 1);
    CHECK(e1_loop_used(&lp) == 1 && !e1_loop_track(&lp, 2 * 1));
    e1_loop_clear(&lp, -1);
    CHECK(e1_loop_used(&lp) == 0 && lp.free_blocks == E1_LOOP_BLOCKS);
    /* a tap starts one too */
    e1_loop_capture(&lp, 1);
    CHECK(e1_loop_tap(&lp, 3, 0) == 1 && e1_loop_track(&lp, 6)->state == E1_TR_REC);
}

static void test_loop_free(void)
{
    /* 120 BPM: 960 clocks/s, step 20 clocks, bar 1920 = 2 s */
    lsetup(E1_LM_FREE);
    e1_loop_capture(&lp, 1);
    run_to(1000); /* pos 960 */
    hand(0, 1000);
    const e1_track_t *t = e1_loop_track(&lp, 0);
    CHECK(t && t->state == E1_TR_REC && t->step == 20 && t->q == 1920 && t->start == 1920 && t->t0 == 960);
    while (lms < 5500) {
        lms++;
        if (lms == 2000)
            hand(0, 5000);
        e1_clock_tick(&clk, lms * 1000u, 1200);
        e1_loop_service(&lp, lms);
    }
    e1_loop_tap(&lp, 0, 0); /* ends at 5300 clocks: 1.76 bars -> 2 bars, pre-roll at the end */
    CHECK(t->state == E1_TR_LOOP && t->n == 192 && t->len == 3840 && t->skip == 25 && t->ofs == 23);
    CHECK(sample_k(t, 0) == 5000 && sample_k(t, 168) == 5000 && sample_k(t, 169) == 1000 &&
          sample_k(t, 191) == 1000);
    run_to(5600); /* pos 5376: phase 3456, in the pre-roll part */
    CHECK(ctl.pos[0] == 1000);
    run_to(6000); /* pos 5760: phase 0 */
    CHECK(ctl.pos[0] == 5000 && e1_loop_progress(&lp, t) == 0);

    /* trimmed: 1.4 bars -> 1 */
    lsetup(E1_LM_FREE);
    e1_loop_capture(&lp, 1);
    run_to(1000);
    hand(0, 1000);
    run_to(4800);
    e1_loop_tap(&lp, 0, 0);
    t = e1_loop_track(&lp, 0);
    CHECK(t->n == 96 && t->skip == 48 && t->ofs == 0 && t->len == 1920);
    CHECK(t->nblk == 3 && lp.free_blocks == E1_LOOP_BLOCKS - 3); /* samples 48..143: blocks 0-2 */

    /* extended: 0.3 bar -> 1, the gap holds the last value */
    lsetup(E1_LM_FREE);
    e1_loop_capture(&lp, 1);
    run_to(1000);
    hand(0, 1000);
    run_to(2000);
    hand(0, 3000);
    run_to(2600);
    e1_loop_capture(&lp, 0);
    t = e1_loop_track(&lp, 0);
    CHECK(t->n == 96 && t->skip == 0 && t->ofs == 48);
    CHECK(sample_k(t, 0) == 1000 && sample_k(t, 1) == 3000 && sample_k(t, 28) == 3000 && sample_k(t, 29) == 3000 &&
          sample_k(t, 47) == 3000 && sample_k(t, 48) == 1000 && sample_k(t, 95) == 1000);

    /* beat quantum */
    lsetup(E1_LM_FREE);
    scene.loop_quant = E1_LQ_BEAT;
    e1_loop_capture(&lp, 1);
    run_to(1000);
    hand(0, 1000);
    CHECK(e1_loop_track(&lp, 0)->start == 960 && e1_loop_track(&lp, 0)->q == 480); /* on a beat: now */
    /* a clock jump ends a synced recording */
    const uint8_t fa = 0xFA;
    e1_clock_midi(&clk, lms * 1000u, &fa, 1);
    lstep();
    CHECK(e1_loop_track(&lp, 0)->state == E1_TR_LOOP);
}

static void test_loop_fixed(void)
{
    lsetup(E1_LM_FIXED);
    scene.loop_len = 4; /* one bar */
    e1_loop_capture(&lp, 1);
    run_to(1000); /* pos 960 */
    hand(0, 0);
    const e1_track_t *t = e1_loop_track(&lp, 0);
    CHECK(t && t->state == E1_TR_COUNTIN && t->start == 1920 && t->maxn == 96 && t->nblk == 2);
    CHECK(lp.free_blocks == E1_LOOP_BLOCKS - 2);
    run_to(1999);
    CHECK(t->state == E1_TR_COUNTIN);
    while (lms < 4100) {
        lms++;
        e1_clock_tick(&clk, lms * 1000u, 1200);
        if (clk.pos >= 1920 && clk.pos < 3830) /* the last sample is at 3820 */
            hand(0, (uint16_t)((clk.pos - 1920) * 5));
        e1_loop_service(&lp, lms);
    }
    CHECK(t->state == E1_TR_LOOP && t->n == 96 && t->len == 1920 && sample_k(t, 24) == 2400);
    CHECK(e1_loop_used(&lp) == 1); /* the hand stopped at the end: nothing re-armed */
    run_to(4500); /* pos 4320: phase 480 */
    CHECK(ctl.pos[0] == 2400);

    /* overdub: cycles on, a touch replaces what's under it */
    lsetup(E1_LM_FIXED);
    scene.loop_len = 4;
    scene.loop_odub = 1;
    e1_loop_capture(&lp, 1);
    run_to(1000);
    hand(0, 3000);
    run_to(4100);
    t = e1_loop_track(&lp, 0);
    CHECK(t->state == E1_TR_REC && t->filled && sample_k(t, 50) == 3000);
    while (lms < 4600) {
        lms++;
        e1_clock_tick(&clk, lms * 1000u, 1200);
        if (lms >= 4500)
            hand(0, 16000);
        e1_loop_service(&lp, lms);
    }
    run_to(5000); /* untouched again: it plays */
    /* 4500-4600 ms = pos 4320-4416 = phase 480-576 = samples 24-28 */
    /* ... and the 150 ms after the last turn: to pos 4558, sample 35 */
    CHECK(sample_k(t, 23) == 3000 && sample_k(t, 24) == 16000 && sample_k(t, 35) == 16000 &&
          sample_k(t, 36) == 3000);
    CHECK(ctl.pos[0] == 3000); /* phase 960 */
    run_to(6510); /* pos 6249: phase 489, next cycle */
    CHECK(ctl.pos[0] == 16000);
    e1_loop_tap(&lp, 0, 0);
    CHECK(t->state == E1_TR_LOOP && t->n == 96);

    /* a hand still turning when the length runs out: ignored till it pauses */
    lsetup(E1_LM_FIXED);
    scene.loop_len = 4;
    e1_loop_capture(&lp, 1);
    run_to(1000);
    hand(0, 0);
    while (lms < 4300) {
        lms++;
        e1_clock_tick(&clk, lms * 1000u, 1200);
        hand(0, (uint16_t)(lms % 1000));
        e1_loop_service(&lp, lms);
    }
    t = e1_loop_track(&lp, 0);
    CHECK(t->state == E1_TR_LOOP && t->hold_off && e1_loop_used(&lp) == 1);
    run_to(4500);
    hand(0, 1); /* paused 200 ms: a new turn re-records */
    CHECK(t->state == E1_TR_COUNTIN && !t->hold_off);
    e1_loop_capture(&lp, 0);

    /* count-in cancelled by a tap; refused when too long or out of memory */
    lsetup(E1_LM_FIXED);
    e1_loop_capture(&lp, 1);
    run_to(100);
    hand(0, 1);
    CHECK(e1_loop_track(&lp, 0)->state == E1_TR_COUNTIN);
    e1_loop_tap(&lp, 0, 0);
    CHECK(e1_loop_used(&lp) == 0 && lp.free_blocks == E1_LOOP_BLOCKS);
    scene.bpm_x10 = 400; /* 40 BPM: 16 bars = 96 s */
    scene.loop_len = 64;
    run_to(700);
    hand(1, 1);
    CHECK(e1_loop_used(&lp) == 0 && (lp.ev & E1_LEV_LONG));
}

static void test_loop_smooth(void)
{
    /* No Sync, 1020 ms: 0 for 500 ms, then 10000 */
    for (int mode = 0; mode < 3; mode++) {
        lsetup(E1_LM_NOSYNC);
        scene.loop_stime = mode ? 10 : 0; /* 100 ms */
        scene.loop_smode = mode == 2 ? E1_SM_WRAP : E1_SM_TAIL;
        e1_loop_capture(&lp, 1);
        hand(0, 0);
        run_to(500);
        hand(0, 10000);
        run_to(1000);
        e1_loop_tap(&lp, 0, 0);
        const e1_track_t *t = e1_loop_track(&lp, 0);
        CHECK(t->len == 1020 && t->first == 0 && t->last == 10000);
        run_to(1000 + (mode == 2 ? 995 : 970)); /* Tail: 50 ms into its 100; Wrap: 25 into its last 50 */
        uint16_t end = ctl.pos[0];
        run_to(1000 + 1020 + 25); /* phase 25 */
        uint16_t start = ctl.pos[0];
        if (mode == 0)
            CHECK(end == 10000 && start == 0);
        else if (mode == 1)
            CHECK(end == 5000 && start == 0); /* Tail: halfway down the 100 ms ramp */
        else
            CHECK(end == 7500 && start == 2500); /* Wrap: through the midpoint, 5000 */
    }
}

static void test_loop_limits(void)
{
    /* every track */
    lsetup(E1_LM_NOSYNC);
    e1_loop_capture(&lp, 1);
    for (int c = 0; c < E1_LOOP_TRACKS + 1; c++) {
        e1_ctl_set_pos(&ctl, c, 0, 5);
        e1_loop_turned(&lp, c, 0);
    }
    CHECK(e1_loop_used(&lp) == E1_LOOP_TRACKS && (lp.ev & E1_LEV_TRACKS));
    CHECK(!e1_loop_track(&lp, E1_LOOP_TRACKS * 2));
    /* 60 s each (3 x 47 blocks), then the 4th gets the last 3 */
    lsetup(E1_LM_NOSYNC);
    e1_loop_capture(&lp, 1);
    for (int c = 0; c < 3; c++)
        hand(c, 100);
    run_to(61000);
    CHECK(lp.ev == E1_LEV_MAXLEN && lp.free_blocks == 3);
    CHECK(e1_loop_track(&lp, 0)->state == E1_TR_LOOP && e1_loop_track(&lp, 0)->n == 3000);
    hand(3, 100);
    run_to(91000);
    CHECK(lp.ev & E1_LEV_FULL);
    CHECK(e1_loop_track(&lp, 6)->state == E1_TR_LOOP && e1_loop_track(&lp, 6)->n == 3 * 64);
    CHECK(lp.free_blocks == 0 && e1_loop_free_s(&lp) == 0);
    hand(4, 5); /* nothing left: refused */
    CHECK(!e1_loop_track(&lp, 8));
    e1_loop_clear(&lp, -1);
    CHECK(lp.free_blocks == E1_LOOP_BLOCKS);
    /* SWAP controls loop each dest */
    lsetup(E1_LM_NOSYNC);
    scene.ctl[0].push = E1_PUSH_SWAP;
    scene.ctl[0].dest[1].type = E1_T_CC7;
    e1_ctl_remap(&ctl);
    e1_loop_capture(&lp, 1);
    e1_ctl_set_pos(&ctl, 0, 1, 300);
    e1_loop_turned(&lp, 0, 1);
    CHECK(e1_loop_track(&lp, 1) && !e1_loop_track(&lp, 0));
}

/* the file buffer, as the app lends it */
static uint16_t lent[(E1_FILE_SIZE + 1) / 2];
static uint16_t snap[4][3000];

static int chain_ok(const e1_track_t *t, int own_only)
{
    uint16_t b = t->head, last = E1_LOOP_NO_BLOCK;
    int n = 0;
    while (b != E1_LOOP_NO_BLOCK) {
        if (own_only && b >= E1_LOOP_BLOCKS)
            return 0;
        last = b;
        b = lp.next[b];
        if (++n > 400)
            return 0;
    }
    return n == t->nblk && last == t->tail;
}

/* every knob in [c0, c1) turning (each its own ramp) until ms */
static void hands_to(int c0, int c1, uint32_t ms)
{
    while (lms < ms) {
        lstep();
        if (lms % 20u == 0)
            for (int c = c0; c < c1; c++)
                hand(c, (uint16_t)((lms * 7u + (uint32_t)c * 1000u) % 16000u));
    }
}

static void test_loop_lend(void)
{
    lsetup(E1_LM_NOSYNC);
    CHECK(e1_loop_reclaim(&lp) == 1); /* nothing lent */
    e1_loop_lend(&lp, lent, sizeof lent);
    CHECK(E1_FILE_SIZE / 128 > E1_LOOP_XMAX && lp.nx == E1_LOOP_XMAX && lp.free_blocks == E1_LOOP_BLOCKS + 128);
    CHECK(e1_loop_free_s(&lp) == 348);
    e1_loop_lend(&lp, lent, sizeof lent); /* already lent: ignored */
    CHECK(lp.free_blocks == E1_LOOP_BLOCKS + 128);
    /* 4 x 60 s = 188 blocks: the own 144, then 44 lent */
    e1_loop_capture(&lp, 1);
    hands_to(0, 4, 61000);
    CHECK(e1_loop_used(&lp) == 4 && e1_loop_busy(&lp) == 0 && lp.free_blocks == 272 - 188 && lp.xfree == 128 - 44);
    for (int c = 0; c < 4; c++) {
        const e1_track_t *t = e1_loop_track(&lp, c * 2);
        CHECK(t->n == 3000 && chain_ok(t, 0));
        for (uint32_t k = 0; k < 3000; k++)
            snap[c][k] = sample_k(t, k);
    }
    /* back: the loops don't fit the own 18 KB, nothing changes */
    CHECK(e1_loop_reclaim(&lp) == 0 && lp.extra && lp.free_blocks == 84);
    /* one loop less: they fit; the lent blocks' samples move */
    e1_loop_clear(&lp, 0);
    CHECK(e1_loop_reclaim(&lp) == 1 && !lp.extra && lp.nx == 0 && lp.free_blocks == 144 - 141);
    memset(lent, 0xFF, sizeof lent); /* the buffer now holds a file */
    int same = 1;
    for (int c = 1; c < 4; c++) {
        const e1_track_t *t = e1_loop_track(&lp, c * 2);
        CHECK(chain_ok(t, 1));
        for (uint32_t k = 0; k < 3000; k++)
            same &= sample_k(t, k) == snap[c][k];
    }
    CHECK(same);
    run_to(62000);
    CHECK(ctl.pos[2] != 0xFFFF && ctl.pos[2] <= E1_VMAX); /* plays from its own blocks */
    /* lent again: free again */
    e1_loop_lend(&lp, lent, sizeof lent);
    CHECK(lp.free_blocks == 3 + 128 && lp.xfree == 128);

    /* taken back in the middle of a recording that's writing into lent blocks */
    lsetup(E1_LM_NOSYNC);
    e1_loop_lend(&lp, lent, sizeof lent);
    e1_loop_capture(&lp, 1);
    hands_to(0, 3, 61000); /* 141 own blocks */
    hands_to(3, 4, 91000); /* 30 s: 3 own + 21 lent so far */
    const e1_track_t *t = e1_loop_track(&lp, 6);
    CHECK(t->state == E1_TR_REC && t->nblk == 24 && lp.xfree == 128 - 21);
    uint32_t n0 = t->n; /* 1500: recording since 61020 */
    uint16_t b = t->head;
    for (uint32_t k = 0; k < n0; k++) {
        if (k && k % E1_LOOP_BLOCK == 0)
            b = lp.next[b];
        snap[0][k] = e1_loop_block(&lp, b)[k % E1_LOOP_BLOCK];
    }
    e1_loop_clear(&lp, 1);
    CHECK(n0 == 1500 && e1_loop_reclaim(&lp) == 1 && chain_ok(t, 1));
    memset(lent, 0xFF, sizeof lent);
    hands_to(3, 4, 101000); /* 10 s more, into own blocks */
    e1_loop_tap(&lp, 3, 0);
    CHECK(t->state == E1_TR_LOOP && t->n == 2000 && chain_ok(t, 1));
    int intact = 1;
    for (uint32_t k = 0; k < t->n; k++)
        intact &= k < n0 ? sample_k(t, k) == snap[0][k] : sample_k(t, k) <= E1_VMAX;
    CHECK(intact);
}

/* ---- snapshots, Random, presets ---- */

static e1_perf_t pf;
static e1_presetfile_t pfile;

static int iabs(int v) { return v < 0 ? -v : v; }

static void perf_setup(void)
{
    setup();
    scene.ctl[15].special = E1_SP_SNAP;
    scene.ctl[14].special = E1_SP_RAND;
    scene.ctl[2].flags = E1_CF_NO_SNAP;
    scene.ctl[3].flags = E1_CF_NO_RANDOM;
    scene.ctl[4].push = E1_PUSH_SWAP;
    scene.ctl[4].dest[1].type = E1_T_CC7;
    scene.page[0].rnd_amt = 50;
    e1_ctl_remap(&ctl);
    e1_perf_init(&pf, &ctl, 12345, 0);
}

/* Page 0: A = 1000, B = 9000 on knobs 1-5 (14-bit), the morph halfway: 5000. */
static void morph_setup(void)
{
    perf_setup();
    for (int e = 0; e < 5; e++) {
        scene.ctl[e].dest[0].type = E1_T_CC14;
        scene.ctl[e].dest[0].number2 = (uint8_t)(scene.ctl[e].dest[0].number + 32);
        scene.ctl[e].dest[0].max = E1_VMAX;
    }
    e1_ctl_remap(&ctl);
    e1_perf_remap(&pf);
    for (int which = 0; which < 2; which++) {
        for (int e = 0; e < 5; e++)
            for (int d = 0; d < 2; d++)
                e1_ctl_set_pos(&ctl, e, d, which ? 9000 : 1000);
        e1_snap_store(&pf, 0, which);
    }
    e1_snap_morph(&pf, 0, 8192);
    e1_perf_service(&pf, 10);
}

static uint16_t morph_to(int m)
{
    e1_snap_morph(&pf, 0, (uint16_t)m);
    e1_perf_service(&pf, 11);
    return ctl.pos[0];
}

/* A morph moves each knob from where it is toward A or B. */
static void test_morph_way(void)
{
    morph_setup();
    CHECK(ctl.pos[0] == 5000 && ctl.pos[2] == 5000);
    /* turned by hand, then one morph step at a time to B: no jump, no stall, B exactly */
    e1_ctl_set_pos(&ctl, 0, 0, 2000);
    int prev = 2000, jump = 0, back = 0, off = 0, mid = 0;
    for (int m = 8193; m <= (int)E1_VMAX; m++) {
        int v = morph_to(m);
        jump |= v - prev > 2;
        back |= v < prev;
        off |= iabs((int)ctl.pos[2] - (1000 + (8000 * m + 8191) / 16383)) > 1; /* untouched: the A-B line */
        if (m == (8192 + (int)E1_VMAX) / 2)
            mid = v;
        prev = v;
    }
    CHECK(!jump && !back && !off && iabs(mid - 5500) <= 2 && prev == 9000);
    /* at B it's back in step with the morph */
    CHECK(morph_to(8192) == 5000 && ctl.pos[2] == 5000);

    /* the other way, from past the line: down to A */
    e1_ctl_set_pos(&ctl, 0, 0, 16000);
    CHECK(iabs(morph_to(8191) - 16000) <= 2 && iabs(morph_to(4096) - 8500) <= 3 && morph_to(0) == 1000);
    /* turned at an end: from there too */
    e1_ctl_set_pos(&ctl, 0, 0, 4000);
    CHECK(iabs(morph_to(1) - 4000) <= 1 && morph_to((int)E1_VMAX) == 9000);
    /* turning back half way: toward A from where it is */
    morph_to(8192);
    e1_ctl_set_pos(&ctl, 0, 0, 2000);
    CHECK(iabs(morph_to(12288) - 5500) <= 2 && iabs(morph_to(8192) - 4000) <= 2);

    /* SWAP: each dest on its own */
    morph_setup();
    e1_ctl_set_pos(&ctl, 4, 1, 7000);
    morph_to(8193);
    CHECK(ctl.pos[8] == 5001 && ctl.pos[9] == 7000);
    morph_to((int)E1_VMAX);
    CHECK(ctl.pos[8] == 9000 && ctl.pos[9] == 9000);

    /* Random and a preset move knobs too */
    morph_setup();
    e1_rand_fire(&pf, 0);
    int r = ctl.pos[0];
    CHECK(r != 5000 && iabs(morph_to(8193) - r) <= 2);
    for (int i = 0; i < E1_SLOTS; i++)
        pfile.pos[i] = 12000;
    e1_preset_apply(&pf, pfile.pos, 0);
    CHECK(iabs(morph_to(8194) - 12000) <= 2);

    /* a knob that joins the members half way starts from where it is */
    morph_setup();
    e1_perf_toggle(&pf, 0, E1_KIND_SNAP);
    morph_to(10000);
    e1_perf_toggle(&pf, 0, E1_KIND_SNAP);
    CHECK(ctl.pos[0] == 5000 && iabs(morph_to(10001) - 5000) <= 2);

    /* two pages morphing in turn (the looper): both stay on their lines */
    morph_setup();
    e1_ctl_set_pos(&ctl, 16, 0, 0);
    e1_snap_store(&pf, 1, 0);
    e1_ctl_set_pos(&ctl, 16, 0, 10000);
    e1_snap_store(&pf, 1, 1);
    off = 0;
    for (int i = 1; i <= 8000; i++) {
        e1_snap_morph(&pf, 0, (uint16_t)(8192 + i));
        e1_snap_morph(&pf, 1, (uint16_t)(E1_VMAX - (unsigned)i));
        e1_perf_service(&pf, 12);
        off |= iabs((int)ctl.pos[0] - (1000 + 8000 * (8192 + i) / 16383)) > 1;
        off |= iabs((int)ctl.pos[32] - (int)(10000 * ((int)E1_VMAX - i) / 16383)) > 1;
    }
    CHECK(!off);
}

/* Whatever moved the knobs, a morph step leaves each between where it was
 * and the end it goes to, and at A / B exactly on it. */
static void test_morph_fuzz(void)
{
    morph_setup();
    uint32_t r = 99;
    int wrong = 0, ends = 0, m = 8192;
    for (int n = 0; n < 60000; n++) {
        r = r * 1103515245u + 12345u;
        uint32_t x = r >> 8;
        int e = (int)(x >> 4) % 5, d = (int)(x >> 8) & 1, v = (int)((x >> 5) % (E1_VMAX + 1u));
        switch (x % 23) {
        case 0: e1_ctl_set_pos(&ctl, e, d, (uint16_t)v); break;
        case 1: e1_rand_fire(&pf, 0); break;
        case 2: e1_perf_toggle(&pf, e, E1_KIND_SNAP); break;
        case 3:
            if (!(x >> 9 & 15u)) {
                e1_snap_store(&pf, 0, d);
                m = e1_snap_pos(&pf, 0);
            }
            break;
        default: {
            int step = x >> 9 & 1 ? (int)(x >> 10) % 5 - 2 : (int)(x >> 10) % 1201 - 600, m1 = m + step;
            m1 = m1 < 0 ? 0 : m1 > (int)E1_VMAX ? (int)E1_VMAX : m1;
            uint16_t was[10];
            memcpy(was, ctl.pos, sizeof was);
            morph_to(m1);
            for (int i = 0; i < 10 && m1 != m; i++) {
                if (!e1_perf_member(&scene, i / 2, E1_KIND_SNAP)) {
                    wrong += ctl.pos[i] != was[i];
                    continue;
                }
                int to = pf.snaps.ab[m1 > m][i & 1 && i / 2 != 4 ? i - 1 : i], p = ctl.pos[i];
                int lo = was[i] < to ? was[i] : to, hi = was[i] < to ? to : was[i];
                const e1_dest_t *y = &scene.ctl[i / 2].dest[i == 9];
                int o = e1_pos_to_out(y, (uint16_t)p);
                wrong += (p < lo - 1 || p > hi + 1) && /* or what it sends is (7-bit) */
                         (o < e1_pos_to_out(y, (uint16_t)lo) || o > e1_pos_to_out(y, (uint16_t)hi));
                if (m1 == 0 || m1 == (int)E1_VMAX) {
                    ends++;
                    wrong += p != to;
                }
            }
            m = m1;
        }
        }
    }
    CHECK(wrong == 0 && ends > 100);
}

/* A host that sends CCs back, two steps late: not a hand, the morph stays on its line. */
static void test_morph_echo(void)
{
    for (int bits14 = 0; bits14 < 2; bits14++) {
        morph_setup();
        if (!bits14) {
            scene.ctl[0].dest[0].type = E1_T_CC7;
            scene.ctl[0].dest[0].max = 127;
            e1_ctl_remap(&ctl);
            e1_perf_remap(&pf);
        }
        const e1_dest_t *x = &scene.ctl[0].dest[0];
        uint8_t st = (uint8_t)(0xB0 | (e1_dest_channel(&scene, 0, 0) & 15));
        uint16_t late[2] = {e1_pos_to_out(x, 5000), e1_pos_to_out(x, 5000)};
        int off = 0;
        for (int m = 8192 + 129; m <= (int)E1_VMAX; m += 129) {
            uint16_t v = morph_to(m);
            off |= iabs((int)v - (1000 + (8000 * m + 8191) / 16383)) > 1;
            uint8_t hi[3] = {st, x->number, (uint8_t)(bits14 ? late[0] >> 7 : late[0])};
            uint8_t lo[3] = {st, x->number2, (uint8_t)(late[0] & 127)};
            e1_ctl_midi_in(&ctl, hi, 3);
            if (bits14)
                e1_ctl_midi_in(&ctl, lo, 3);
            late[0] = late[1];
            late[1] = e1_pos_to_out(x, v);
        }
        CHECK(!off);
        /* but a value of the host's own counts */
        uint8_t own[3] = {st, x->number, 10};
        morph_to(8192);
        e1_ctl_midi_in(&ctl, own, 3);
        int p = ctl.pos[0];
        CHECK(p < 1400 && iabs(morph_to(8193) - p) <= 2);
        morph_to((int)E1_VMAX);
        morph_to(8192);
        own[2] = 55; /* where the morph just was, but long after */
        e1_perf_service(&pf, 1000);
        e1_ctl_midi_in(&ctl, own, 3);
        p = ctl.pos[0];
        e1_snap_morph(&pf, 0, 8193);
        e1_perf_service(&pf, 1001);
        CHECK(p > 7000 && iabs((int)ctl.pos[0] - p) <= 2);
        /* turned by hand, that CC sent back late: still the hand's */
        morph_setup();
        morph_to((int)E1_VMAX);
        e1_ctl_set_pos(&ctl, 0, 0, 6000);
        own[2] = 46;
        e1_ctl_midi_in(&ctl, own, 3);
        p = ctl.pos[0];
        CHECK(iabs(p - 6000) < 130 && iabs(morph_to((int)E1_VMAX - 1) - p) <= 2);
    }
}

static void test_perf(void)
{
    perf_setup();
    CHECK(e1_perf_special(&scene, 0, E1_KIND_SNAP) == 15 && e1_perf_special(&scene, 0, E1_KIND_RAND) == 14 &&
          e1_perf_special(&scene, 1, E1_KIND_SNAP) == -1);
    CHECK(e1_perf_member(&scene, 0, E1_KIND_SNAP) && !e1_perf_member(&scene, 2, E1_KIND_SNAP) &&
          e1_perf_member(&scene, 2, E1_KIND_RAND) && !e1_perf_member(&scene, 3, E1_KIND_RAND) &&
          !e1_perf_member(&scene, 15, E1_KIND_SNAP) && !e1_dest_active(&scene, 15, 0));
    CHECK(ctl.pos[28] == e1_rand_amount_pos(50) && ctl.pos[29] == ctl.pos[28]); /* the Random knob shows the amount */
    CHECK(e1_rand_amount_pos(1) == 0 && e1_rand_amount_pos(200) == E1_VMAX);
    /* a special knob sends nothing */
    service();
    sink_clear(&sink);
    e1_ctl_turn(&ctl, 15, 3, now);
    service();
    CHECK(sink.len[2] == 0 && ctl.pos[30] > 0);
    e1_ctl_set_pos(&ctl, 15, 0, 0);
    CHECK(e1_perf_service(&pf, 10) == 0); /* no A / B: the morph does nothing */

    /* store A, then B: nothing moves */
    for (int e = 0; e < 5; e++)
        e1_ctl_set_pos(&ctl, e, 0, 1000);
    e1_ctl_set_pos(&ctl, 4, 1, 2000);
    e1_snap_store(&pf, 0, 0);
    CHECK(pf.snaps.set[0] == E1_SNAP_A && ctl.pos[30] == 0 && pf.snaps_dirty);
    for (int e = 0; e < 5; e++)
        e1_ctl_set_pos(&ctl, e, 0, 9000);
    e1_ctl_set_pos(&ctl, 4, 1, 4000);
    e1_snap_store(&pf, 0, 1);
    CHECK(pf.snaps.set[0] == (E1_SNAP_A | E1_SNAP_B) && ctl.pos[30] == E1_VMAX && e1_snap_pos(&pf, 0) == E1_VMAX);
    e1_perf_service(&pf, 20);
    CHECK(ctl.pos[0] == 9000);
    /* the Snapshot knob morphs; knob 2 isn't a member; SWAP knob 4: both dests */
    e1_ctl_set_pos(&ctl, 15, 0, 8192);
    CHECK(e1_perf_service(&pf, 30) & E1_EV_VALUES);
    CHECK(ctl.pos[0] == 5000 && ctl.pos[4] == 9000 && ctl.pos[8] == 5000 && ctl.pos[9] == 3000);
    CHECK(e1_bit(ctl.dirty, 0)); /* sent like a turn */
    /* a member turned by hand stays until the next morph move */
    e1_ctl_set_pos(&ctl, 0, 0, 100);
    e1_perf_service(&pf, 40);
    CHECK(ctl.pos[0] == 100);
    /* external: absolute and relative */
    e1_snap_morph(&pf, 0, 0);
    e1_perf_service(&pf, 50);
    CHECK(ctl.pos[0] == 1000 && ctl.pos[30] == 0);
    e1_snap_nudge(&pf, 0, 64);
    e1_perf_service(&pf, 60);
    CHECK(ctl.pos[30] == 8192 && ctl.pos[0] == 5000);
    e1_snap_nudge(&pf, 0, -100);
    CHECK(ctl.pos[30] == 0);
    /* a page with no Snapshot knob keeps a morph position of its own */
    for (int e = 0; e < 4; e++)
        e1_ctl_set_pos(&ctl, 16 + e, 0, 0);
    e1_snap_store(&pf, 1, 0);
    for (int e = 0; e < 4; e++)
        e1_ctl_set_pos(&ctl, 16 + e, 0, 16000);
    e1_snap_store(&pf, 1, 1);
    e1_snap_morph(&pf, 1, 0);
    e1_perf_service(&pf, 70);
    CHECK(ctl.pos[32] == 0 && ctl.pos[38] == 0 && e1_snap_pos(&pf, 1) == 0);
    /* a preset as A */
    for (int i = 0; i < E1_SLOTS; i++)
        pfile.pos[i] = 4321;
    e1_snap_from(&pf, 1, 0, pfile.pos);
    e1_snap_morph(&pf, 1, 1);
    e1_perf_service(&pf, 71);
    CHECK(ctl.pos[32] <= 2); /* from where it is: no jump to the new A */
    e1_snap_morph(&pf, 1, E1_VMAX);
    e1_perf_service(&pf, 72);
    CHECK(ctl.pos[32] == 16000);
    e1_snap_morph(&pf, 1, 0);
    e1_perf_service(&pf, 73);
    CHECK(ctl.pos[32] == 4321);

    /* Random: knob 3 out, the specials untouched, 50 % = within a quarter of the range */
    for (int e = 0; e < 14; e++)
        e1_ctl_set_pos(&ctl, e, 0, 8000);
    e1_ctl_set_pos(&ctl, 4, 1, 8000);
    uint16_t snap_k = ctl.pos[30], amt_k = ctl.pos[28];
    e1_rand_fire(&pf, 0);
    int moved = 0, within = 1;
    for (int e = 0; e < 14; e++) {
        int d = (int)ctl.pos[e * 2] - 8000;
        within &= iabs(d) <= (int)(E1_VMAX / 4u) + 1;
        moved += d != 0;
    }
    CHECK(moved == 13 && within && ctl.pos[6] == 8000 && ctl.pos[9] != 8000 && ctl.pos[30] == snap_k &&
          ctl.pos[28] == amt_k);
    /* 200 %: anywhere, folded back at the ends */
    pf.edited = 0;
    e1_rand_amount(&pf, 0, 250);
    CHECK(scene.page[0].rnd_amt == 200 && pf.edited && ctl.pos[28] == E1_VMAX);
    int hi = 0;
    for (int n = 0; n < 20; n++) {
        for (int e = 0; e < 14; e++)
            e1_ctl_set_pos(&ctl, e, 0, 0);
        e1_rand_fire(&pf, 0);
        for (int e = 0; e < 14; e++)
            hi += ctl.pos[e * 2] > 12000;
    }
    CHECK(hi > 20);
    /* the Random knob sets the amount */
    pf.edited = 0;
    e1_ctl_set_pos(&ctl, 14, 0, e1_rand_amount_pos(120));
    e1_perf_service(&pf, 80);
    CHECK(scene.page[0].rnd_amt == 120 && pf.edited);
    /* glide 1 s; a hand turn leaves it */
    e1_rand_glide(&pf, 0, 99);
    CHECK(scene.page[0].rnd_glide == E1_RND_GLIDE_MAX);
    e1_rand_glide(&pf, 0, 10);
    for (int e = 0; e < 14; e++)
        e1_ctl_set_pos(&ctl, e, 0, 8000);
    e1_perf_service(&pf, 1000);
    e1_rand_fire(&pf, 0);
    CHECK(pf.g_page == 0 && ctl.pos[0] == 8000);
    uint16_t to0 = pf.g_to[0];
    e1_perf_service(&pf, 1500);
    CHECK(iabs((int)ctl.pos[0] - (8000 + ((int)to0 - 8000) / 2)) <= 1);
    e1_ctl_set_pos(&ctl, 1, 0, 777);
    e1_perf_touched(&pf, 1, 0);
    e1_perf_service(&pf, 2000);
    CHECK(ctl.pos[0] == to0 && ctl.pos[2] == 777 && pf.g_page == -1);

    /* members */
    e1_perf_toggle(&pf, 2, E1_KIND_SNAP);
    CHECK(e1_perf_member(&scene, 2, E1_KIND_SNAP));
    e1_perf_toggle(&pf, 15, E1_KIND_SNAP); /* a special: no */
    CHECK(scene.ctl[15].flags == 0);
    e1_perf_toggle_page(&pf, 0, E1_KIND_RAND); /* knob 3 out: all in */
    CHECK(e1_perf_member(&scene, 3, E1_KIND_RAND) && e1_perf_member(&scene, 0, E1_KIND_RAND));
    e1_perf_toggle_page(&pf, 0, E1_KIND_RAND); /* all in: none */
    CHECK(!e1_perf_member(&scene, 3, E1_KIND_RAND) && !e1_perf_member(&scene, 0, E1_KIND_RAND) &&
          e1_perf_member(&scene, 0, E1_KIND_SNAP));

    /* presets: every position but the specials' */
    for (int e = 0; e < 14; e++)
        e1_ctl_set_pos(&ctl, e, 0, (uint16_t)(e * 1000));
    e1_ctl_set_pos(&ctl, 4, 1, 1234);
    e1_preset_capture(&ctl, pfile.pos);
    e1_preset_seal(&pfile);
    CHECK(e1_preset_check(&pfile, (int)sizeof pfile) && memcmp(pfile.hdr, "E1PR", 4) == 0);
    CHECK(!e1_preset_check(&pfile, (int)sizeof pfile - 1));
    pfile.pos[3] ^= 1;
    CHECK(!e1_preset_check(&pfile, (int)sizeof pfile));
    pfile.pos[3] ^= 1;
    for (int e = 0; e < 14; e++)
        e1_ctl_set_pos(&ctl, e, 0, 50);
    e1_ctl_set_pos(&ctl, 15, 0, 3333);
    e1_perf_service(&pf, 2100);
    service();
    memset(ctl.force, 0, sizeof ctl.force);
    e1_preset_apply(&pf, pfile.pos, 0);
    CHECK(ctl.pos[2] == 1000 && ctl.pos[26] == 13000 && ctl.pos[9] == 1234 && ctl.pos[30] == 3333 &&
          !e1_bit(ctl.force, 0));
    e1_perf_service(&pf, 2200);
    CHECK(ctl.pos[2] == 1000); /* the morph position didn't move: no morph */
    e1_preset_apply(&pf, pfile.pos, 1); /* Auto Transmit: every page */
    CHECK(e1_bit(ctl.force, 0) && e1_bit(ctl.force, 5 * 32) && !e1_bit(ctl.force, 30));

    /* snaps.bin */
    e1_snaps_seal(&pf);
    CHECK(e1_snaps_check(&pf, (int)sizeof pf.snaps) && pf.snaps.set[0] == 3 && memcmp(pf.snaps.hdr, "E1SN", 4) == 0);
    pf.snaps.ab[1][5] ^= 1;
    CHECK(!e1_snaps_check(&pf, (int)sizeof pf.snaps) && pf.snaps.set[0] == 0);
}

/* push = anchor with a ramp: the page's, a knob's own, taken out by a turn */
static void test_anchor_ramp(void)
{
    perf_setup();
    scene.ctl[0].push = scene.ctl[1].push = E1_PUSH_ANCHOR;
    scene.ctl[0].dest[0].anchor = 0;
    scene.ctl[1].dest[0].anchor = 127;
    e1_perf_service(&pf, 1000);
    e1_ctl_set_pos(&ctl, 0, 0, 10000);
    CHECK(!e1_anchor_ramp(&pf, 0)); /* no ramp: the caller jumps */
    CHECK(!e1_anchor_ramp(&pf, 2)); /* not an anchor push */
    scene.page[0].anc_ramp = 10;    /* 1 s */
    CHECK(E1_KNOB_RAMP(&scene, 0) == 1000);
    CHECK(e1_anchor_ramp(&pf, 0) && e1_anchor_ramping(&pf, 0) && ctl.pos[0] == 10000);
    e1_perf_service(&pf, 1500);
    CHECK(iabs((int)ctl.pos[0] - 5000) <= 1 && ctl.pos[1] == ctl.pos[0]);
    e1_perf_service(&pf, 2000);
    CHECK(ctl.pos[0] == 0 && !e1_anchor_ramping(&pf, 0));
    CHECK(!e1_anchor_ramp(&pf, 0)); /* already there: jump (sent again) */
    /* the knob's own: 0.2 s (3 = 0.2 s), and a turn takes it out */
    scene.ctl[1].dest[0].ramp = 3;
    CHECK(E1_KNOB_RAMP(&scene, 1) == 200);
    e1_ctl_set_pos(&ctl, 1, 0, 0);
    CHECK(e1_anchor_ramp(&pf, 1));
    e1_perf_service(&pf, 2100);
    CHECK(iabs((int)ctl.pos[2] - (int)E1_VMAX / 2) <= 1);
    e1_ctl_set_pos(&ctl, 1, 0, 300);
    e1_perf_touched(&pf, 1, 0);
    e1_perf_service(&pf, 2300);
    CHECK(ctl.pos[2] == 300 && !e1_anchor_ramping(&pf, 1));
    /* the knob's own 0 s (1) beats the page's 1 s */
    scene.ctl[1].dest[0].ramp = 1;
    CHECK(!e1_anchor_ramp(&pf, 1));
    /* Random takes a member out; more than E1_RAMPS at once: the oldest goes */
    e1_ctl_set_pos(&ctl, 0, 0, 9000);
    CHECK(e1_anchor_ramp(&pf, 0));
    e1_rand_fire(&pf, 0);
    CHECK(!e1_anchor_ramping(&pf, 0));
    for (int c = 16; c < 16 + E1_RAMPS + 1; c++) {
        scene.ctl[c].push = E1_PUSH_ANCHOR;
        scene.page[1].anc_ramp = 20;
        e1_ctl_set_pos(&ctl, c, 0, 5000);
        pf.now_ms += 10;
        CHECK(e1_anchor_ramp(&pf, c));
    }
    CHECK(!e1_anchor_ramping(&pf, 16) && e1_anchor_ramping(&pf, 17) && e1_anchor_ramping(&pf, 16 + E1_RAMPS));
    CHECK(ctl.pos[32] == e1_out_to_pos(&scene.ctl[16].dest[0], scene.ctl[16].dest[0].anchor) && e1_bit(ctl.dirty, 32) &&
          ctl.pos[34] == 5000); /* the bumped one: at its anchor, owed; the next still ramping */
    e1_preset_apply(&pf, pfile.pos, 0);
    CHECK(pf.r_mask == 0);
}

static void test_router_perf(void)
{
    perf_setup();
    scene.pc_channel = 16;
    e1_router_t r;
    e1_router_init(&r, &ctl);
    e1_cmd_t st = {E1_CMD_SNAP_STORE, 1, {0}};
    CHECK(e1_router_cmd(&r, &st) == E1_ERR_NOT_YET); /* no perf */
    r.perf = &pf;
    const uint8_t a[3] = {0xBF, 102, 127}, b[3] = {0xBF, 103, 1}, fire[3] = {0xBF, 108, 127};
    for (int e = 0; e < 4; e++)
        e1_ctl_set_pos(&ctl, e, 0, 2000);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, a, 3));
    for (int e = 0; e < 4; e++)
        e1_ctl_set_pos(&ctl, e, 0, 10000);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, b, 3));
    CHECK(pf.snaps.set[0] == 3 && pf.snaps.ab[0][0] == 2000 && pf.snaps.ab[1][0] == 10000);
    /* CC 115: absolute, 0 too; CC 114 relative */
    const uint8_t m0[3] = {0xBF, 115, 0}, m64[3] = {0xBF, 115, 64}, up[3] = {0xBF, 114, 1}, dn[3] = {0xBF, 114, 127};
    CHECK(e1_ctl_midi_in(&ctl, m0, 3) == E1_EV_REMOTE);
    e1_router_events(&r, E1_EV_REMOTE);
    e1_perf_service(&pf, 1);
    CHECK(ctl.pos[30] == 0 && ctl.pos[0] == 2000);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, m64, 3));
    CHECK(ctl.pos[30] == (64u * E1_VMAX + 63u) / 127u);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, up, 3));
    CHECK(ctl.pos[30] == (64u * E1_VMAX + 63u) / 127u + 128u);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, dn, 3));
    e1_router_events(&r, e1_ctl_midi_in(&ctl, dn, 3));
    CHECK(ctl.pos[30] == (64u * E1_VMAX + 63u) / 127u - 128u);
    /* CC 116 / 117 (Snapshot / Random knob held): commands, the app's; 118 isn't one */
    const uint8_t h1[3] = {0xBF, 117, 127}, h0[3] = {0xBF, 116, 0}, f118[3] = {0xBF, 118, 5};
    uint16_t before = ctl.pos[30];
    CHECK(e1_ctl_midi_in(&ctl, h1, 3) == E1_EV_REMOTE && ctl.remote_cc == 117 && ctl.remote_val == 127 &&
          e1_router_events(&r, E1_EV_REMOTE) == 0 && ctl.pos[30] == before);
    CHECK(e1_ctl_midi_in(&ctl, h0, 3) == E1_EV_REMOTE && ctl.remote_cc == 116 && ctl.remote_val == 0 &&
          e1_router_events(&r, E1_EV_REMOTE) == 0);
    CHECK(!(e1_ctl_midi_in(&ctl, f118, 3) & E1_EV_REMOTE));
    /* CC 112: amount; CC 108: fire */
    const uint8_t more[3] = {0xBF, 112, 5}, less[3] = {0xBF, 112, 126};
    e1_router_events(&r, e1_ctl_midi_in(&ctl, more, 3));
    CHECK(scene.page[0].rnd_amt == 55);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, less, 3));
    CHECK(scene.page[0].rnd_amt == 53);
    for (int e = 0; e < 4; e++)
        e1_ctl_set_pos(&ctl, e, 0, 8000);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, fire, 3));
    CHECK(ctl.pos[0] != 8000 || ctl.pos[2] != 8000);
    /* CC 108's "up" (a gate's release) fires nothing: the app lets go of the hold */
    uint16_t held0 = ctl.pos[0], held2 = ctl.pos[2];
    const uint8_t fire0[3] = {0xBF, 108, 0};
    CHECK(e1_ctl_midi_in(&ctl, fire0, 3) == E1_EV_REMOTE && e1_router_events(&r, E1_EV_REMOTE) == 0 &&
          ctl.pos[0] == held0 && ctl.pos[2] == held2);
    /* SysEx */
    e1_cmd_t amt = {E1_CMD_RAND_AMOUNT, 2, {72, 1}}, mo = {E1_CMD_MORPH, 1, {127}}, rn = {E1_CMD_RANDOM, 0, {0}};
    CHECK(e1_router_cmd(&r, &amt) == E1_OK && scene.page[0].rnd_amt == 200);
    CHECK(e1_router_cmd(&r, &mo) == E1_OK && ctl.pos[30] == E1_VMAX);
    st.data[0] = 1;
    CHECK(e1_router_cmd(&r, &st) == E1_OK && pf.snaps.ab[1][0] == ctl.pos[0]);
    CHECK(e1_router_cmd(&r, &rn) == E1_OK);
    /* parse: lengths and ranges */
    e1_cmd_t c;
    const uint8_t ok15[] = {0xF0, 0x7D, 0x45, 0x31, 0x15, 0x48, 0x01, 0xF7}, bad15[] = {0xF0, 0x7D, 0x45, 0x31, 0x15, 0, 0, 0xF7},
                  ld2[] = {0xF0, 0x7D, 0x45, 0x31, 0x01, 3, 2, 0xF7}, ld3[] = {0xF0, 0x7D, 0x45, 0x31, 0x01, 3, 3, 0xF7},
                  ss2[] = {0xF0, 0x7D, 0x45, 0x31, 0x13, 2, 0xF7}, mo1[] = {0xF0, 0x7D, 0x45, 0x31, 0x16, 0x7F, 0xF7};
    CHECK(e1_proto_parse(ok15, 8, &c) == 1 && e1_proto_parse(bad15, 8, &c) == -E1_ERR_BAD_ARG);
    CHECK(e1_proto_parse(ld2, 8, &c) == 1 && c.n == 2 && e1_proto_parse(ld3, 8, &c) == -E1_ERR_BAD_ARG);
    CHECK(e1_proto_parse(ss2, 7, &c) == -E1_ERR_BAD_ARG && e1_proto_parse(mo1, 7, &c) == 1);

    /* preset names (SysEx 32), saved in snaps.bin */
    const uint8_t nm[] = {0xF0, 0x7D, 0x45, 0x31, 0x32, 2, 'V', 'e', 'r', 's', 'e', 0xF7},
                  nm_long[] = {0xF0, 0x7D, 0x45, 0x31, 0x32, 2, 'V', 'e', 'r', 's', 'e', 's', 0xF7},
                  nm_slot[] = {0xF0, 0x7D, 0x45, 0x31, 0x32, 16, 'a', 0xF7},
                  nm_ctl[] = {0xF0, 0x7D, 0x45, 0x31, 0x32, 1, 'a', 0x0A, 0xF7},
                  nm_none[] = {0xF0, 0x7D, 0x45, 0x31, 0x32, 0xF7};
    CHECK(e1_proto_parse(nm_long, sizeof nm_long, &c) == -E1_ERR_BAD_MSG);
    CHECK(e1_proto_parse(nm_slot, sizeof nm_slot, &c) == -E1_ERR_BAD_ARG);
    CHECK(e1_proto_parse(nm_ctl, sizeof nm_ctl, &c) == -E1_ERR_BAD_ARG);
    CHECK(e1_proto_parse(nm_none, sizeof nm_none, &c) == -E1_ERR_BAD_MSG);
    pf.snaps_dirty = 0;
    CHECK(e1_proto_parse(nm, sizeof nm, &c) == 1 && e1_router_cmd(&r, &c) == E1_OK);
    CHECK(memcmp(pf.snaps.names[2], "Verse", 5) == 0 && pf.snaps_dirty);
    pf.snaps_dirty = 0;
    CHECK(e1_router_cmd(&r, &c) == E1_OK && !pf.snaps_dirty); /* the same name: nothing to save */
    e1_cmd_t ren = {E1_CMD_PRESET_NAME, 3, {2, 'A', 'b'}}, clr = {E1_CMD_PRESET_NAME, 1, {2}};
    CHECK(e1_router_cmd(&r, &ren) == E1_OK && memcmp(pf.snaps.names[2], "Ab\0\0\0", 5) == 0 && pf.snaps_dirty);
    CHECK(e1_router_cmd(&r, &clr) == E1_OK && pf.snaps.names[2][0] == 0);
    CHECK(e1_router_cmd(&r, &ren) == E1_OK);
    /* snaps.bin keeps them; a format 1 file (no names) loads with none */
    e1_snaps_seal(&pf);
    CHECK(e1_snaps_check(&pf, (int)sizeof pf.snaps) && memcmp(pf.snaps.names[2], "Ab", 3) == 0 &&
          pf.snaps.hdr[4] == E1_SNAP_FMT);
    uint16_t ab0 = pf.snaps.ab[0][0];
    e1_file_seal_as(pf.snaps.hdr, "E1SN", 1u, 0, (uint32_t)(E1_SNAP_V1_SIZE - E1_FILE_HDR));
    CHECK(e1_snaps_check(&pf, (int)E1_SNAP_V1_SIZE) && pf.snaps.names[2][0] == 0 && pf.snaps.ab[0][0] == ab0);
    CHECK(!e1_snaps_check(&pf, (int)sizeof pf.snaps)); /* a format 1 header on a format 2 length */
    /* junk in a name: cut at the first non-ASCII byte */
    memcpy(pf.snaps.names[4], "ab\x01" "cd", 5);
    e1_snaps_seal(&pf);
    CHECK(e1_snaps_check(&pf, (int)sizeof pf.snaps) && memcmp(pf.snaps.names[4], "ab\0\0\0", 5) == 0);
}

static void test_router_looper(void)
{
    lsetup(E1_LM_NOSYNC);
    scene.pc_channel = 16;
    e1_router_t r;
    e1_router_init(&r, &ctl);
    r.loop = &lp;
    e1_state_t st;
    e1_router_state_due(&r, &st);
    CHECK(st.capture == 0 && st.playing == 1);
    e1_router_state_sent(&r, &st);
    e1_cmd_t cap = {E1_CMD_CAPTURE, 1, {2}}, play = {E1_CMD_PLAY, 1, {0}};
    CHECK(e1_router_cmd(&r, &cap) == E1_OK && lp.capture == 1);
    CHECK(e1_router_cmd(&r, &play) == E1_OK && lp.playing == 0);
    CHECK(e1_router_state_due(&r, &st) == 1 && st.capture == 1 && st.playing == 0);
    hand(2, 50);
    ctl.page = 0;
    e1_cmd_t clr = {E1_CMD_CLEAR, 1, {3}};
    CHECK(e1_router_cmd(&r, &clr) == E1_OK && e1_loop_used(&lp) == 1);
    clr.data[0] = 2;
    CHECK(e1_router_cmd(&r, &clr) == E1_OK && e1_loop_used(&lp) == 0);
    hand(4, 50);
    clr.data[0] = 0x7F;
    CHECK(e1_router_cmd(&r, &clr) == E1_OK && e1_loop_used(&lp) == 0);
    /* control CCs on channel 16 */
    const uint8_t c109[3] = {0xBF, 109, 127}, c110[3] = {0xBF, 110, 1}, c111[3] = {0xBF, 111, 64},
                  c109z[3] = {0xBF, 109, 0}, c109ch1[3] = {0xB0, 109, 127};
    uint32_t ev = e1_ctl_midi_in(&ctl, c109, 3);
    CHECK(ev == E1_EV_REMOTE && ctl.remote_cc == 109);
    e1_router_events(&r, ev);
    CHECK(lp.capture == 0);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, c110, 3));
    CHECK(lp.playing == 1);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, c109z, 3)); /* value 0: nothing */
    CHECK(lp.capture == 0);
    e1_loop_capture(&lp, 1);
    hand(5, 9);
    e1_router_events(&r, e1_ctl_midi_in(&ctl, c111, 3));
    CHECK(e1_loop_used(&lp) == 0);
    CHECK(e1_ctl_midi_in(&ctl, c109ch1, 3) == 0); /* another channel: plain feedback (unmapped) */
    /* a dest on CC 109 of the control channel never takes feedback */
    scene.ctl[0].dest[0].channel = 16;
    scene.ctl[0].dest[0].number = 109;
    e1_ctl_remap(&ctl);
    uint16_t before = ctl.pos[0];
    e1_ctl_midi_in(&ctl, c109, 3);
    CHECK(ctl.pos[0] == before);
    /* without a looper: not yet */
    r.loop = 0;
    CHECK(e1_router_cmd(&r, &cap) == E1_ERR_NOT_YET);
}

/* The outgoing SysEx queue: order, room, the skipped end. */
static void test_sxq(void)
{
    static e1_sxq_t q;
    uint8_t m[E1_PROTO_MAX], port;
    const uint8_t *got;
    int n;
    for (int i = 0; i < E1_PROTO_MAX; i++)
        m[i] = (uint8_t)(i * 7 + 1);
    e1_sxq_init(&q);
    CHECK(!e1_sxq_front(&q, &port, &got, &n));
    CHECK(!e1_sxq_put(&q, 0, m, 0) && !e1_sxq_put(&q, 0, m, E1_PROTO_MAX + 1) && !e1_sxq_put(&q, 0xFF, m, 5) &&
          q.dropped == 3);
    /* small ones: 38 x (2 + 8) fit in 384, the 39th doesn't */
    int put = 0;
    for (int i = 0; i < 40; i++) {
        m[0] = (uint8_t)i;
        put += e1_sxq_put(&q, (uint8_t)(i % 3), m, 8);
    }
    CHECK(put == 38 && q.dropped == 5);
    int order = 1;
    for (int i = 0; i < 38; i++) {
        order &= e1_sxq_front(&q, &port, &got, &n) && n == 8 && got[0] == i && port == i % 3 && got[1] == m[1];
        e1_sxq_pop(&q);
    }
    CHECK(order && !e1_sxq_front(&q, &port, &got, &n) && q.used == 0);
    /* two editor chunks fit, then 6 small ones */
    m[0] = 0xA1;
    CHECK(e1_sxq_put(&q, 4, m, E1_PROTO_MAX) && e1_sxq_put(&q, 4, m, E1_PROTO_MAX));
    put = 0;
    for (int i = 0; i < 8; i++)
        put += e1_sxq_put(&q, 1, m, 8);
    CHECK(put == 6 && !e1_sxq_put(&q, 4, m, E1_PROTO_MAX));
    while (e1_sxq_front(&q, &port, &got, &n))
        e1_sxq_pop(&q);
    /* the end skipped: chunk 1 out, chunk 3 goes to 0 behind chunk 2 */
    CHECK(e1_sxq_put(&q, 4, m, E1_PROTO_MAX) && e1_sxq_put(&q, 5, m, E1_PROTO_MAX));
    e1_sxq_pop(&q);
    m[0] = 0xC3;
    CHECK(e1_sxq_put(&q, 6, m, E1_PROTO_MAX) && q.used == E1_SXQ_BYTES && q.head == 2 + E1_PROTO_MAX);
    CHECK(!e1_sxq_put(&q, 1, m, 1)); /* full */
    CHECK(e1_sxq_front(&q, &port, &got, &n) && port == 5 && got[0] == 0xA1);
    e1_sxq_pop(&q);
    CHECK(e1_sxq_front(&q, &port, &got, &n) && port == 6 && got[0] == 0xC3 && n == E1_PROTO_MAX &&
          got[E1_PROTO_MAX - 1] == m[E1_PROTO_MAX - 1] && q.tail == 0);
    e1_sxq_pop(&q);
    CHECK(!e1_sxq_front(&q, &port, &got, &n) && q.used == 0);
    /* stress: random sizes in and out against a plain FIFO of what went in */
    static uint8_t ref[4096][3]; /* port, length, first byte */
    int rin = 0, rout = 0, ok = 1;
    uint32_t r = 12345u;
    e1_sxq_init(&q);
    for (int step = 0; step < 20000 && rin < 4096; step++) {
        r = r * 1664525u + 1013904223u;
        if ((r >> 8) % 3) {
            int len = 1 + (int)((r >> 12) % (r >> 30 ? 12u : (uint32_t)E1_PROTO_MAX));
            m[0] = (uint8_t)step;
            if (len > 1)
                m[len - 1] = (uint8_t)(step ^ len);
            unsigned before = q.used;
            if (e1_sxq_put(&q, (uint8_t)(step % 7), m, len)) {
                ref[rin][0] = (uint8_t)(step % 7);
                ref[rin][1] = (uint8_t)len;
                ref[rin][2] = (uint8_t)step;
                rin++;
            } else {
                ok &= before + 2u + (unsigned)len > E1_SXQ_BYTES - 0u || q.head + 2u + (unsigned)len > E1_SXQ_BYTES;
            }
        } else if (e1_sxq_front(&q, &port, &got, &n)) {
            ok &= rout < rin && port == ref[rout][0] && n == ref[rout][1] && got[0] == ref[rout][2] &&
                  (n == 1 || got[n - 1] == (uint8_t)(ref[rout][2] ^ (uint8_t)n));
            e1_sxq_pop(&q);
            rout++;
        }
        ok &= q.used <= E1_SXQ_BYTES;
    }
    while (e1_sxq_front(&q, &port, &got, &n)) {
        ok &= port == ref[rout][0] && n == ref[rout][1] && got[0] == ref[rout][2];
        e1_sxq_pop(&q);
        rout++;
    }
    CHECK(ok && rout == rin && rin > 1000 && q.used == 0);
}

/* ---- editing on the E16 (menu.h) ---- */

static e1_menu_t menu;

static int row_is(const e1_menu_t *m, int row, const char *name, const char *val)
{
    char n[E1_MENU_NAME], v[E1_MENU_VALUE];
    e1_menu_row(m, row, n, v);
    int ok = !strcmp(n, name) && (!val || !strcmp(v, val));
    if (!ok)
        printf("  row %d: \"%s\" = \"%s\"\n", row, n, v);
    return ok;
}

/* tap a row, turn, tap: one value changed */
static void set_row(e1_menu_t *m, int row, int steps, int coarse)
{
    m->cur = (uint8_t)row;
    e1_menu_tap(m);
    e1_menu_turn(m, steps, coarse);
    e1_menu_tap(m);
}

static void test_menu(void)
{
    e1_scene_default(&scene);
    e1_menu_t *m = &menu;
    char t[E1_MENU_TITLE];
    e1_menu_open(m, &scene, 2); /* P1 K3 */
    e1_menu_title(m, t);
    CHECK(!strcmp(t, "P1 K3 CC3"));
    CHECK(e1_menu_rows(m) == 14); /* push none: no push CC rows */
    CHECK(row_is(m, 0, "Label", "CC3") && row_is(m, 1, "Colour", "custom") && row_is(m, 3, "Dest 1", ">"));

    /* colour: from "custom" to the palette's first, Shift: 1/16 of it */
    m->cur = 1;
    CHECK(e1_menu_tap(m) == E1_MN_EDITING);
    e1_menu_turn(m, 1, 0);
    CHECK(scene.ctl[2].rgb[0] == 255 && scene.ctl[2].rgb[1] == 0 && scene.ctl[2].rgb[2] == 0 && row_is(m, 1, "Colour", "hue 1"));
    e1_menu_turn(m, 1, 1);
    CHECK(row_is(m, 1, "Colour", "hue 5") && scene.ctl[2].rgb[0] == 128);
    CHECK(e1_menu_tap(m) == E1_MN_EDITED && m->changed && !m->editing);
    e1_menu_turn(m, 100, 0); /* the cursor stops at the ends */
    CHECK(m->cur == 13 && m->top == 13 - E1_MENU_ROWS + 1);
    e1_menu_turn(m, -100, 0);
    CHECK(m->cur == 0 && m->top == 0);

    /* Dest 1: 14-bit rescales the range and pairs the LSB */
    e1_dest_t *x = &scene.ctl[2].dest[0];
    x->max = 100;
    m->cur = 3;
    CHECK(e1_menu_tap(m) == E1_MN_OPENED && m->level == E1_MN_DEST && m->dest == 0);
    e1_menu_title(m, t);
    CHECK(!strcmp(t, "P1 K3 dest 1"));
    set_row(m, 0, 1, 0);
    CHECK(x->type == E1_T_CC14 && x->number2 == 35 && x->max == 12900 && row_is(m, 0, "Type", "CC 14-bit"));
    CHECK(e1_menu_rows(m) == 11 && row_is(m, 4, "LSB CC", "35") && row_is(m, 10, "Learn", ""));
    set_row(m, 3, 2, 0); /* CC 3 -> 5: the paired LSB follows */
    CHECK(x->number == 5 && x->number2 == 37);
    set_row(m, 8, 4, 0); /* display: custom adds from / to / decimals / unit */
    CHECK(x->display == E1_DISP_CUSTOM && e1_menu_rows(m) == 15 && row_is(m, 9, "From", "0") && row_is(m, 12, "Unit", "-"));
    set_row(m, 11, 1, 0);
    set_row(m, 9, -5, 0);
    CHECK(x->disp_dec == 1 && x->disp_lo == -5 && row_is(m, 9, "From", "-0.5"));
    m->cur = 12; /* the unit: knob n turns character n */
    CHECK(e1_menu_tap(m) == E1_MN_OPENED && m->level == E1_MN_TEXT);
    int len;
    CHECK(e1_menu_text(m, 0, &len) == x->unit && len == E1_UNIT_LEN && e1_menu_text(m, 1, &len) == 0);
    e1_menu_text_turn(m, 0, 4);
    e1_menu_text_turn(m, 2, 2);
    CHECK(!memcmp(x->unit, "D B", 3) && m->text_pos == 2);
    e1_menu_text_turn(m, 2, -2);
    CHECK(x->unit[0] == 'D' && !x->unit[1] && !x->unit[2]);
    e1_menu_text_turn(m, 7, 1); /* no character 8 */
    CHECK(e1_menu_back(m) == 0 && m->level == E1_MN_DEST && m->cur == 12 && row_is(m, 12, "Unit", "D"));
    m->cur = 14; /* Learn: the next CC in */
    CHECK(e1_menu_tap(m) == E1_MN_LEARNING && m->learn && row_is(m, 14, "Learn", "send a CC"));
    const uint8_t note[3] = {0x94, 60, 100}, cc[3] = {0xB4, 74, 99};
    CHECK(e1_menu_learn(m, note, 3) == 0 && m->learn);
    CHECK(e1_menu_learn(m, cc, 3) == 1 && !m->learn && x->channel == 5 && x->number == 74 && x->number2 == 106);
    CHECK(e1_menu_back(m) == 0 && m->level == E1_MN_KNOB && m->cur == 3);

    /* a CC push: a free CC and its rows */
    set_row(m, 5, 4, 0);
    CHECK(scene.ctl[2].push == E1_PUSH_CC_MOM && scene.ctl[2].push_cc == 20 && e1_menu_rows(m) == 17 &&
          row_is(m, 6, "Push CC", "20") && row_is(m, 7, "Push ch", "page"));
    /* special: one of a kind a page; hides the dests, push and mode */
    scene.ctl[7].special = E1_SP_RAND;
    set_row(m, 2, 2, 0);
    CHECK(scene.ctl[2].special == E1_SP_RAND && scene.ctl[7].special == E1_SP_NONE && scene.ctl[2].push == E1_PUSH_NONE);
    CHECK(e1_menu_rows(m) == 8 && row_is(m, 3, "Copy", "") && row_is(m, 4, "Paste", "empty"));

    /* copy K3, paste onto K4 (the clipboard outlives the menu), clear */
    m->cur = 3;
    CHECK(e1_menu_tap(m) == E1_MN_COPIED);
    e1_menu_open(m, &scene, 3);
    CHECK(e1_menu_rows(m) == 14 && row_is(m, 10, "Paste", ""));
    m->cur = 10;
    CHECK(e1_menu_tap(m) == E1_MN_PASTED && scene.ctl[3].special == E1_SP_RAND && scene.ctl[2].special == E1_SP_NONE &&
          !memcmp(scene.ctl[3].label, "CC3", 4));
    CHECK(m->cur == 7 && e1_menu_rows(m) == 8);
    m->cur = 5;
    CHECK(e1_menu_tap(m) == E1_MN_CLEARED && scene.ctl[3].special == E1_SP_NONE && scene.ctl[3].dest[0].number == 4 &&
          !memcmp(scene.ctl[3].label, "CC4", 4));

    /* the page and the scene */
    m->cur = 12;
    CHECK(e1_menu_tap(m) == E1_MN_OPENED && m->level == E1_MN_PAGE);
    e1_menu_title(m, t);
    CHECK(!strcmp(t, "page 1") && row_is(m, 1, "Channel", "1"));
    set_row(m, 1, 3, 0);
    CHECK(scene.page[0].channel == 4 && e1_menu_back(m) == 0 && m->cur == 12);
    m->cur = 13;
    e1_menu_tap(m);
    set_row(m, 1, -100, 0);
    CHECK(scene.accel == E1_ACC_DIV8);
    set_row(m, 1, 100, 0);
    CHECK(scene.accel == E1_ACC_FINE3 && row_is(m, 1, "Mode", "fine3")); /* never Scene or Steps */
    set_row(m, 9, 1, 0);
    CHECK(scene.ssaver == E1_SSAVER_DEFAULT + 1 && row_is(m, 9, "Saver", "11 min"));
    m->cur = 0;
    e1_menu_tap(m);
    e1_menu_text_turn(m, 0, 1);
    CHECK(scene.title[0] == 'e' && !memcmp(scene.title, "eefault", 8));
    CHECK(e1_scene_sanitize(&scene) == 0);
    CHECK(e1_menu_back(m) == 0 && m->level == E1_MN_SCENE && e1_menu_back(m) == 0 && m->level == E1_MN_KNOB);
    CHECK(e1_menu_back(m) == 1); /* from the top: leave */

    /* a label: knobs 1-10, knobs 11-15 the grid's short label */
    e1_menu_open(m, &scene, 0);
    e1_menu_tap(m);
    CHECK(m->level == E1_MN_TEXT && e1_menu_text(m, 0, &len) == scene.ctl[0].label && len == E1_LABEL_LEN);
    CHECK(e1_menu_text(m, 1, &len) == scene.ctl[0].abbr && len == E1_ABBR_LEN);
    e1_menu_text_turn(m, 10, 1);
    e1_menu_text_turn(m, 15, 1);
    CHECK(scene.ctl[0].abbr[0] == 'A' && !scene.ctl[0].abbr[1]);
    e1_menu_title(m, t);
    CHECK(!strcmp(t, "P1 K1 label"));
    CHECK(e1_scene_sanitize(&scene) == 0);
}

/* Anything the knobs can do keeps the scene valid and the menu sane. */
/* Display Live dB: Min / Max / Anchor read and turn in dB. */
static void test_menu_livedb(void)
{
    e1_scene_default(&scene);
    e1_menu_t *m = &menu;
    e1_dest_t *x = &scene.ctl[2].dest[0];
    e1_menu_open(m, &scene, 2);
    m->cur = 3;
    e1_menu_tap(m);
    set_row(m, 0, 1, 0); /* CC 14-bit: rows 5 Min, 6 Max, 7 Anchor, 8 Display */
    CHECK(row_is(m, 5, "Min", "0") && row_is(m, 6, "Max", "16383"));
    set_row(m, 8, 99, 0); /* the last display */
    CHECK(x->display == E1_DISP_LIVEDB && row_is(m, 8, "Display", "Live dB") && e1_menu_rows(m) == 11);
    CHECK(row_is(m, 5, "Min", "-inf") && row_is(m, 6, "Max", "+6.0dB") && x->min == 0 && x->max == 16383);
    set_row(m, 6, -60, 0); /* 0.1 dB a step */
    CHECK(x->max == 13926 && row_is(m, 6, "Max", "0.0dB"));
    set_row(m, 5, 1, 0);
    CHECK(row_is(m, 5, "Min", "-69.9dB"));
    set_row(m, 5, -1, 0);
    CHECK(x->min == 0 && row_is(m, 5, "Min", "-inf"));
    set_row(m, 5, 34, 1); /* Shift: 1 dB a step */
    CHECK(x->min == e1_livedb_out(E1_T_CC14, -360) && row_is(m, 5, "Min", "-36.0dB"));
    set_row(m, 7, 58, 1);
    CHECK(row_is(m, 7, "Anchor", "-12.0dB"));
    set_row(m, 6, 99, 1); /* stops at the ends */
    CHECK(x->max == 16383 && row_is(m, 6, "Max", "+6.0dB"));
    set_row(m, 5, -99, 1);
    CHECK(x->min == 0);
    set_row(m, 0, -1, 0); /* 7 bits: a step is a CC value at least */
    x->min = 0;
    x->max = 127; /* no LSB row: 4 Min, 5 Max */
    set_row(m, 5, -1, 0);
    CHECK(x->max == 126 && row_is(m, 5, "Max", "+5.7dB"));
    set_row(m, 5, -18, 0);
    CHECK(x->max == 108 && row_is(m, 5, "Max", "0.0dB"));
    set_row(m, 4, 1, 1);
    CHECK(x->min == 1 && row_is(m, 4, "Min", "-67.2dB"));
}

static void test_menu_fuzz(void)
{
    static e1_scene_t s2;
    varied_scene(&s2);
    e1_scene_sanitize(&s2);
    e1_menu_t *m = &menu;
    e1_menu_open(m, &s2, 37);
    uint32_t r = 777;
    int bad = 0, insane = 0, leaves = 0, levels[5] = {0};
    for (int i = 0; i < 30000; i++) {
        r = r * 1103515245u + 12345u;
        uint32_t a = r >> 8;
        switch (a % 9) {
        case 0: case 1: e1_menu_turn(m, (int)(a >> 4) % 7 - 3, (int)(a >> 3) & 1); break;
        case 2: case 3: e1_menu_tap(m); break;
        case 4:
            if (e1_menu_back(m)) {
                leaves++;
                e1_menu_open(m, &s2, (int)((a >> 5) % E1_CONTROLS));
            }
            break;
        case 5: e1_menu_text_turn(m, (int)(a >> 4) % 16, (int)(a >> 8) % 9 - 4); break;
        case 6: {
            const uint8_t msg[3] = {(uint8_t)(0xB0 | (a & 15)), (uint8_t)((a >> 4) & 127), 64};
            e1_menu_learn(m, msg, 3);
            break;
        }
        default: {
            char n[E1_MENU_NAME], v[E1_MENU_VALUE], t[E1_MENU_TITLE];
            for (int row = 0; row < e1_menu_rows(m); row++) {
                e1_menu_row(m, row, n, v);
                insane += strlen(n) >= sizeof n || strlen(v) >= sizeof v || !n[0];
            }
            e1_menu_title(m, t);
            insane += strlen(t) >= sizeof t;
            break;
        }
        }
        int rows = e1_menu_rows(m);
        insane += m->level != E1_MN_TEXT && (m->cur >= rows || m->top > m->cur || m->cur >= m->top + E1_MENU_ROWS);
        levels[m->level]++;
        if (i % 97 == 0)
            bad += e1_scene_sanitize(&s2) != 0;
    }
    CHECK(bad == 0 && e1_scene_sanitize(&s2) == 0);
    CHECK(insane == 0);
    CHECK(leaves > 10 && levels[E1_MN_DEST] && levels[E1_MN_PAGE] && levels[E1_MN_SCENE] && levels[E1_MN_TEXT]);
}

int main(void)
{
    test_mapping();
    test_accel();
    test_fine();
    test_steps();
    test_push_cc();
    test_menu();
    test_menu_livedb();
    test_menu_fuzz();
    test_turn_cc7();
    test_cc14_order();
    test_dual_and_swap();
    test_anchor();
    test_links();
    test_feedback();
    test_pages_and_pc();
    test_out_budget();
    test_proto();
    test_router();
    test_uroboros();
    test_value_text();
    test_livedb();
    test_store();
    test_pack7();
    test_editor();
    test_sanitize();
    test_clock();
    test_loop_nosync();
    test_loop_free();
    test_loop_fixed();
    test_loop_smooth();
    test_loop_limits();
    test_loop_lend();
    test_perf();
    test_morph_way();
    test_morph_echo();
    test_morph_fuzz();
    test_anchor_ramp();
    test_router_perf();
    test_router_looper();
    test_sxq();
    printf("core: %d checks, %d failed\n", checks, fails);
    printf("sizes: scene %u B, ctl %u B, out %u B, looper %u B, clock %u B\n", (unsigned)sizeof(e1_scene_t),
           (unsigned)sizeof(e1_ctl_t), (unsigned)sizeof(e1_out_t), (unsigned)sizeof(e1_looper_t),
           (unsigned)sizeof(e1_clock_t));
    return fails ? 1 : 0;
}
