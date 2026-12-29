/*
 * Host render of ui.c: draws a few frames of the uroboros scene and writes
 * them to <out> as records of 1024 B framebuffer + 16 x 16 x 3 B LEDs (the
 * values ui.c sends, 0..85). test/uirender.py turns that into a PNG.
 *
 *   uirender <out.bin>
 */
#include <stdio.h>
#include <string.h>
#include "ui.h"

extern const e1_scene_t e1_scene_uroboros;

static uint8_t fb[E16_FB_SIZE], leds[16][16][3];
static FILE *out;

static uint8_t *display_fb(void) { return fb; }
static void display_present(void) {}
static void leds_set(int r, int i, uint8_t R, uint8_t G, uint8_t B)
{
    leds[r][i][0] = R;
    leds[r][i][1] = G;
    leds[r][i][2] = B;
}
static int leds_show(void) { return 1; }

static e1_scene_t scene;
static e1_ctl_t ctl;
static e1_clock_t clk;
static e1_looper_t lp;
static uint32_t ms;

static void run_to(uint32_t t)
{
    while (ms < t) {
        ms++;
        e1_clock_tick(&clk, ms * 1000u, scene.bpm_x10);
        e1_loop_service(&lp, ms);
    }
}

static void frame(e1_view_t *v)
{
    ui_leds(v);
    ui_oled(v);
    fwrite(fb, 1, sizeof fb, out);
    fwrite(leds, 1, sizeof leds, out);
}

int main(int argc, char **argv)
{
    int saver_only = argc == 3 && !strcmp(argv[2], "saver"); /* 32 screensaver frames, 1 s apart */
    if ((argc != 2 && !saver_only) || !(out = fopen(argv[1], "wb"))) {
        fprintf(stderr, "usage: uirender <out.bin> [saver]\n");
        return 2;
    }
    static e16_api_t api;
    api.display_fb = display_fb;
    api.display_present = display_present;
    api.leds_set = leds_set;
    api.leds_show = leds_show;
    ui_init(&api);

    scene = e1_scene_uroboros;
    e1_scene_sanitize(&scene);
    e1_ctl_init(&ctl, &scene);
    for (int c = 0; c < E1_CONTROLS; c++) /* a spread of positions */
        ctl.pos[c * 2] = ctl.pos[c * 2 + 1] = (uint16_t)((c * 2731u) % (E1_VMAX + 1));
    /* knob 5 on page 1: a custom dB display, bipolar */
    e1_dest_t *x = &scene.ctl[4].dest[0];
    x->display = E1_DISP_CUSTOM;
    x->dflags = E1_DF_BIPOLAR;
    x->disp_dec = 1;
    x->disp_lo = -120;
    x->disp_hi = 120;
    memcpy(x->unit, "dB", 2);
    ctl.pos[4 * 2] = 5000;
    /* knob 6: a long label, a long value */
    memcpy(scene.ctl[5].label, "Wavefolder", 10);
    x = &scene.ctl[5].dest[0];
    x->display = E1_DISP_CUSTOM;
    x->dflags = 0;
    x->disp_dec = 3;
    x->disp_lo = -32768;
    x->disp_hi = 32767;
    memcpy(x->unit, "kHz", 3);
    ctl.pos[5 * 2] = 1200;

    e1_view_t v = {.ctl = &ctl, .view = E1_VIEW_CONTROL, .touch_ctl = -1, .now_ms = 100000u,
                   .hold_touch = -1, .sp_held = -1, .preset_loaded = -1, .preset_hl = -1};
    if (saver_only) {
        v.saver = 1;
        for (uint32_t t = 0; t < 32; t++) {
            v.now_ms = t * 1000u;
            frame(&v);
        }
        fclose(out);
        return 0;
    }
    frame(&v);                       /* 0: the grid */
    v.touch_ms = v.now_ms;
    int bip = -1;
    for (int e = 0; e < E1_ENCODERS && bip < 0; e++)
        if (scene.ctl[e].dest[0].dflags & E1_DF_BIPOLAR && e != 4)
            bip = e;
    v.touch_ctl = bip >= 0 ? bip : 0; /* 1: a bipolar knob from the scene */
    frame(&v);
    v.touch_ctl = 4;                 /* 2: the dB knob */
    frame(&v);
    v.touch_ctl = 5;                 /* 3: long label, long value */
    frame(&v);
    v.touch_ctl = 0;                 /* 4: a plain knob */
    frame(&v);
    v.touch_ctl = -1;
    v.view = E1_VIEW_PAGES;          /* 5: pages */
    frame(&v);
    v.view = E1_VIEW_CONTROL;
    scene.led_level = 40;            /* 6: dimmer, no background */
    scene.bg_level = 0;
    frame(&v);
    scene.led_level = 100;           /* 7: full, strong background */
    scene.bg_level = 60;
    frame(&v);
    scene.led_level = E1_LED_DEFAULT;
    scene.bg_level = E1_BG_DEFAULT;
    e1_control_t *sw = &scene.ctl[7]; /* 8: a SWAP knob on Dest 2 with its own label */
    sw->push = E1_PUSH_SWAP;
    sw->dest[1] = sw->dest[0];
    sw->dest[1].number = 30;
    memcpy(sw->label2, "resonance", 9);
    e1_ctl_remap(&ctl);
    e1_ctl_push(&ctl, 7);
    v.touch_ctl = 7;
    v.touch_ms = v.now_ms;
    frame(&v);
    v.touch_ctl = -1;                /* 9: the grid shows label2 there too */
    frame(&v);

    /* the looper: Free Sync, a loop on knob 3, knob 1 recording, knob 6 counting in (Fixed) */
    e1_clock_init(&clk, 0, scene.bpm_x10);
    e1_loop_init(&lp, &ctl, &clk, 0);
    v.loop = &lp;
    v.clk = &clk;
    scene.loop_mode = E1_LM_FREE;
    e1_loop_capture(&lp, 1);
    run_to(100);
    for (uint32_t t = 100; t < 2500; t += 10) {
        e1_ctl_set_pos(&ctl, 2, 0, (uint16_t)(8000 + (t % 800) * 8));
        e1_loop_turned(&lp, 2, 0);
        run_to(t + 10);
    }
    e1_loop_tap(&lp, 2, 0);
    run_to(2600);
    e1_ctl_set_pos(&ctl, 0, 0, 3000);
    e1_loop_turned(&lp, 0, 0);
    scene.loop_mode = E1_LM_FIXED;
    e1_ctl_set_pos(&ctl, 5, 0, 3000);
    e1_loop_turned(&lp, 5, 0);
    scene.loop_mode = E1_LM_FREE;
    run_to(3000);
    v.now_ms = ms;
    frame(&v);                       /* 10: armed, recording, a loop, count-in */
    v.view = E1_VIEW_PAGES;          /* 11: pages: End (recording), Play */
    frame(&v);
    v.confirm = 1;                   /* 12: clear all loops? */
    frame(&v);
    v.confirm = 0;
    v.view = E1_VIEW_CONTROL;
    v.hold = 1;                      /* 13: the Hold menu, knobs 1-8, Mode touched */
    v.hold_touch = 1;
    frame(&v);
    scene.loop_mode = E1_LM_FIXED;   /* 14: knobs 9-16, Len touched */
    scene.loop_len = 6;
    v.hold_half = 1;
    v.hold_touch = 9;
    frame(&v);
    scene.loop_mode = E1_LM_FREE;
    v.hold = 0;
    e1_loop_capture(&lp, 0);         /* 15: capture off, stopped */
    e1_loop_play(&lp, 0);
    run_to(3500);
    v.now_ms = ms;
    frame(&v);

    /* the overlay's transport icon (loops stopped): plain, then left of a SWAP tag */
    v.touch_ms = v.now_ms;
    v.touch_ctl = 0;                 /* 16 */
    frame(&v);
    v.touch_ctl = 7;                 /* 17 */
    frame(&v);
    v.touch_ctl = -1;

    /* phase 6: knob 15 Snapshot ("Morph"), knob 16 Random (no label) */
    static e1_perf_t P;
    scene.ctl[14].special = E1_SP_SNAP;
    scene.ctl[14].push = E1_PUSH_NONE;
    memcpy(scene.ctl[14].label, "Morph\0\0\0\0\0", 10);
    scene.ctl[15].special = E1_SP_RAND;
    scene.ctl[15].push = E1_PUSH_NONE;
    memset(scene.ctl[15].label, 0, E1_LABEL_LEN);
    scene.ctl[1].flags |= E1_CF_NO_SNAP;
    scene.ctl[3].flags |= E1_CF_NO_SNAP | E1_CF_NO_RANDOM;
    scene.ctl[9].flags |= E1_CF_NO_RANDOM;
    e1_ctl_remap(&ctl);
    e1_perf_init(&P, &ctl, 1u, ms);
    e1_perf_remap(&P);
    v.perf = &P;
    e1_snap_store(&P, 0, 0);
    frame(&v);                       /* 18: grid, only A: the Morph ring's track + A end */
    v.touch_ms = v.now_ms;
    v.touch_ctl = 14;                /* 19: Morph turned: "set B" */
    frame(&v);
    for (int c = 0; c < 14; c++)
        ctl.pos[c * 2] = ctl.pos[c * 2 + 1] = (uint16_t)(E1_VMAX - ctl.pos[c * 2]);
    e1_snap_store(&P, 0, 1);
    ctl.pos[14 * 2] = ctl.pos[14 * 2 + 1] = (uint16_t)(E1_VMAX * 37u / 100u);
    e1_perf_service(&P, ms);
    frame(&v);                       /* 20: Morph at 37 % */
    v.touch_ctl = 15;                /* 21: Random's amount */
    frame(&v);
    scene.page[0].rnd_glide = 5;     /* 22: Random held + turned: its glide */
    v.touch_glide = 1;
    frame(&v);
    v.touch_glide = 0;
    v.touch_ctl = -1;
    v.sp_held = 14;                  /* 23: Morph held: snapshot members */
    v.sp_kind = E1_KIND_SNAP;
    v.sp_ms = v.now_ms - 1000u;
    frame(&v);
    v.sp_turn = 2;                   /* 24: ... and turned right */
    frame(&v);
    v.sp_turn = 0;
    v.sp_held = 15;                  /* 25: Random held: its members */
    v.sp_kind = E1_KIND_RAND;
    frame(&v);
    v.sp_held = -1;
    v.view = E1_VIEW_PRESETS;        /* 26: presets: 1, 3, 6 stored, 3 loaded, 6 highlighted */
    v.presets = 1u | 4u | 32u;
    v.preset_loaded = 2;
    v.preset_hl = 5;
    frame(&v);
    v.preset_hl = -1;                /* 27: from Prst: no highlight */
    frame(&v);
    v.view = E1_VIEW_PAGES;          /* 28: pages: Prst lit */
    frame(&v);
    v.view = E1_VIEW_CONTROL;
    v.rmt_kind = E1_RMT_MORPH;       /* 29: remote morph (CC 115): the Morph knob's overlay */
    v.rmt_ms = v.now_ms;
    frame(&v);
    ctl.page = 1;                    /* 30: remote Random amount (CC 112), page 2: no Random knob */
    v.rmt_kind = E1_RMT_RAND;
    frame(&v);
    ctl.page = 0;
    v.flash = "snapshot A stored";   /* 31: remote store A (CC 102): a newer flash wins */
    v.flash_ms = v.now_ms + 1u;
    v.now_ms += 2u;
    frame(&v);
    v.flash = 0;
    v.rmt_kind = E1_RMT_NONE;
    memcpy(scene.ctl[5].abbr, "Fold", 4); /* 32: short labels: "Wavefolder" -> Fold, knob 2 -> SIZE */
    memcpy(scene.ctl[1].abbr, "SIZE", 4);
    frame(&v);
    memset(scene.ctl[5].abbr, 0, E1_ABBR_LEN);
    memset(scene.ctl[1].abbr, 0, E1_ABBR_LEN);
    v.view = E1_VIEW_PRESETS;        /* 33: presets named (SysEx 32): 3 Verse loaded, 6 Drop, 9 Outro empty */
    memcpy(P.snaps.names[2], "Verse", 5);
    memcpy(P.snaps.names[5], "Drop", 4);
    memcpy(P.snaps.names[8], "Outro", 5);
    v.preset_hl = 5;
    frame(&v);
    v.preset_hl = -1;
    v.view = E1_VIEW_CONTROL;
    v.saver = 1;                     /* 34-36: the screensaver */
    for (uint32_t t = 0; t < 3; t++) {
        v.now_ms = 1000u + t * 4700u;
        frame(&v);
    }
    v.saver = 0;
    v.now_ms = 20000u;
    v.sp_held = E1_ENCODERS;         /* 37: Random held from outside (CC 117): no knob framed */
    v.sp_kind = E1_KIND_RAND;
    v.sp_ms = v.now_ms - 1000u;
    frame(&v);
    ctl.page = 1;                    /* 38: Snapshot held from outside (CC 116), page 2: no special knob */
    v.sp_kind = E1_KIND_SNAP;
    frame(&v);
    ctl.page = 0;
    v.sp_held = -1;
    v.touch_ctl = -1;
    uint8_t rgb0[3], rgb1[3];
    memcpy(rgb0, scene.ctl[0].rgb, 3);
    memcpy(rgb1, scene.ctl[1].rgb, 3);
    memcpy(scene.ctl[0].rgb, "\x3c\x3c\x3c", 3); /* 39: knob 1 dark grey (dim), knob 2 black (off); */
    memset(scene.ctl[1].rgb, 0, 3);                /*     the bipolar knob at the clockwise end: 8-15 */
    uint16_t bip_pos = ctl.pos[bip * 2];
    ctl.pos[bip * 2] = E1_VMAX;
    frame(&v);
    ctl.pos[bip * 2] = 0;                          /* 40: ... and at the other end: 0-7 */
    frame(&v);
    const e1_dest_t *bd = &scene.ctl[bip].dest[0]; /* 41: ... centred ((min + max + 1) / 2): none */
    ctl.pos[bip * 2] = e1_out_to_pos(bd, (uint16_t)((bd->min + bd->max + 1) / 2));
    frame(&v);
    ctl.pos[bip * 2] = e1_out_to_pos(bd, (uint16_t)((bd->min + bd->max + 1) / 2 + 1));
    frame(&v);                                     /* 42: ... one step up: LED 8 */
    ctl.pos[bip * 2] = bip_pos;
    memcpy(scene.ctl[0].rgb, rgb0, 3);
    memcpy(scene.ctl[1].rgb, rgb1, 3);
    uint16_t p0 = ctl.pos[0], p1 = ctl.pos[2];
    ctl.pos[0] = 0;                                /* 43: knob 1 at 0: none lit; knob 2 at the top: all 16 */
    ctl.pos[2] = E1_VMAX;
    frame(&v);
    ctl.pos[0] = 1;                                /* 44: knob 1 one step up: LED 0; knob 2 one down: 0-14 */
    ctl.pos[2] = E1_VMAX - 1;
    frame(&v);
    scene.ctl[0].accel = E1_ACC_STEPS + 5 - 2;    /* 45: Steps: knob 1, 5 states, at 3 (9000): */
    scene.ctl[1].accel = E1_ACC_STEPS;            /*     LEDs 6-8, the split bar; knob 2, 2 states, */
    ctl.pos[0] = 9000;                            /*     on: LEDs 8-15 */
    ctl.pos[2] = E1_VMAX;
    v.touch_ctl = 0;
    v.touch_ms = v.now_ms;
    frame(&v);
    ctl.pos[0] = 0;                               /* 46: ... knob 1 at the first state, knob 2 off */
    ctl.pos[2] = 100;
    frame(&v);
    v.touch_ctl = -1;
    scene.ctl[0].accel = scene.ctl[1].accel = E1_ACC_SCENE;
    ctl.pos[0] = p0;
    ctl.pos[2] = p1;

    /* editing on the E16 (menu.h), on a copy of the scene */
    static e1_scene_t ms;
    static e1_menu_t m;
    ms = scene;
    e1_menu_open(&m, &ms, 2);                     /* 47: knob 3's list, the cursor on Colour */
    v.menu = &m;
    e1_menu_turn(&m, 1, 0);
    frame(&v);
    e1_menu_turn(&m, 2, 0);                       /* 48: Dest 1, changing Max (boxed) */
    e1_menu_tap(&m);
    e1_menu_turn(&m, 6, 0);
    e1_menu_tap(&m);
    e1_menu_turn(&m, -1, 1);
    frame(&v);
    e1_menu_tap(&m);                              /* 49: a custom display: scrolled, the bar */
    ms.ctl[2].dest[0].display = E1_DISP_CUSTOM;
    ms.ctl[2].dest[0].disp_hi = 1000;
    ms.ctl[2].dest[0].disp_dec = 1;
    memcpy(ms.ctl[2].dest[0].unit, "Hz", 3);
    e1_menu_turn(&m, 5, 0);
    frame(&v);
    e1_menu_back(&m);                             /* 50: the label, its 4th character turned */
    m.cur = 0;
    e1_menu_tap(&m);
    e1_menu_text_turn(&m, 3, 1);
    frame(&v);
    e1_menu_back(&m);                             /* 51: the scene's list */
    e1_menu_turn(&m, 99, 0);
    e1_menu_tap(&m);
    e1_menu_turn(&m, 7, 0);
    frame(&v);
    v.menu = 0;
    v.view = E1_VIEW_CONTROL;
    v.touch_ctl = -1;
    v.rmt_kind = E1_RMT_MORPH;                    /* 52: morph at 100 %: the widest header, "100.0%" */
    v.rmt_ms = v.now_ms;
    ctl.pos[28] = ctl.pos[29] = E1_VMAX;
    frame(&v);
    ctl.pos[28] = ctl.pos[29] = 901;              /* 53: "05.5%" */
    frame(&v);
    v.rmt_kind = 0;
    e1_dest_t d0 = scene.ctl[0].dest[0], *ld = &scene.ctl[0].dest[0]; /* 54: Live dB, -36 .. 0 dB, halfway */
    ld->type = E1_T_CC14;
    ld->display = E1_DISP_LIVEDB;
    ld->dflags = 0;
    ld->min = e1_livedb_out(E1_T_CC14, -360);
    ld->max = e1_livedb_out(E1_T_CC14, 0);
    ld->anchor = e1_livedb_out(E1_T_CC14, -120);
    ctl.pos[0] = E1_VMAX / 2 + 1;
    v.touch_ctl = 0;
    v.touch_ms = v.now_ms;
    frame(&v);
    ld->min = 0;                                  /* 55: ... from -inf, at the bottom */
    ctl.pos[0] = 0;
    frame(&v);
    v.touch_ctl = -1;
    ms = scene;                                   /* 56: its Min / Max / Anchor in the Edit menu */
    e1_menu_open(&m, &ms, 0);
    v.menu = &m;
    e1_menu_turn(&m, 3, 0);
    e1_menu_tap(&m);
    e1_menu_turn(&m, 6, 0);
    e1_menu_tap(&m);
    e1_menu_turn(&m, 2, 0);
    e1_menu_turn(&m, -8, 1);
    e1_menu_tap(&m);
    e1_menu_turn(&m, 2, 0);
    frame(&v);
    v.menu = 0;
    *ld = d0;
    ctl.pos[0] = p0;
    fclose(out);
    printf("uirender: 57 frames (bipolar knob %d)\n", bip + 1);
    return 0;
}
