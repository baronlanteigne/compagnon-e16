/*
 * Compagnon: ring and OLED drawing for the front end (app.c). Pure drawing:
 * everything shown comes in through e1_view_t; the only api calls are the
 * display and LED ones. Pixel/text helpers after Swell's ui.c (MIT,
 * Charles Vestal).
 */
#ifndef E1_UI_H
#define E1_UI_H
#include <stdint.h>
#include "e16_app.h"
#include "clock.h"
#include "ctl.h"
#include "loop.h"
#include "perf.h"
#include "menu.h"

enum { E1_VIEW_CONTROL, E1_VIEW_PAGES, E1_VIEW_PRESETS };

/* The Hold menu (Shift held): what each knob does (spec/looper.md). */
enum { E1_HOLD_NONE, E1_HOLD_CAPT, E1_HOLD_MODE, E1_HOLD_SMOD, E1_HOLD_STME, E1_HOLD_PLAY, E1_HOLD_BPM,
       E1_HOLD_CLR, E1_HOLD_QNTZ, E1_HOLD_LEN, E1_HOLD_ODUB };
static const uint8_t e1_hold_items[16] = {
    E1_HOLD_CAPT, E1_HOLD_MODE, E1_HOLD_SMOD, E1_HOLD_STME,
    E1_HOLD_PLAY, E1_HOLD_BPM,  E1_HOLD_NONE, E1_HOLD_CLR,
    E1_HOLD_QNTZ, E1_HOLD_LEN,  E1_HOLD_ODUB, E1_HOLD_NONE,
    E1_HOLD_NONE, E1_HOLD_NONE, E1_HOLD_NONE, E1_HOLD_NONE,
};

#define E1_TOUCH_SHOW_MS 700u   /* a turned knob shows its value this long */
#define E1_FLASH_MS 1500u
#define E1_SP_SHOW_MS 250u      /* a special knob held this long shows its members */
#define E1_REMOTE_SHOW_MS 1200u /* a remote Random amount / morph shows this long */

enum { E1_RMT_NONE, E1_RMT_RAND, E1_RMT_MORPH };

typedef struct {
    const e1_ctl_t *ctl;
    int view;               /* E1_VIEW_* */
    int touch_ctl;          /* the control last turned or pushed, -1 none */
    uint32_t touch_ms;      /* ... when */
    const char *flash;      /* a short message for the header, or 0 */
    uint32_t flash_ms;      /* ... shown since */
    uint8_t unsaved;        /* the scene differs from its file: a dot in the header */
    uint32_t now_ms;
    const e1_looper_t *loop; /* 0: nothing of the looper is shown */
    const e1_clock_t *clk;
    uint8_t hold;           /* the Hold menu is up (Shift held), over either view */
    uint8_t hold_half;      /* ... showing knobs 1-8 (0) or 9-16 (1) */
    int hold_touch;         /* ... the knob last used there, -1 none */
    uint8_t confirm;        /* pages view: "clear all loops?" (tap 3 yes, any other no) */
    const e1_perf_t *perf;  /* snapshots, Random */
    int sp_held;            /* a special knob held (encoder): its members are shown; -1 none */
    uint32_t sp_ms;         /* ... since (shown after E1_SP_SHOW_MS, so a tap doesn't flicker) */
    uint8_t sp_kind;        /* ... E1_KIND_* */
    int sp_turn;            /* Snapshot held + turned: < 0 stores A, > 0 B on release */
    uint8_t touch_glide;    /* the overlay shows Random's glide (Random knob held + turned) */
    uint16_t presets;       /* stored preset slots, a bit each */
    int preset_loaded;      /* the last loaded / stored slot, -1 none */
    int preset_hl;          /* the presets view's highlight (CC 113), -1 none */
    uint8_t saver;          /* the screensaver is up */
    uint8_t rmt_kind;       /* a remote command's overlay: E1_RMT_* */
    uint32_t rmt_ms;        /* ... since */
    const e1_menu_t *menu;  /* editing on the E16 (menu.h), over everything; 0 none */
} e1_view_t;

void ui_init(const e16_api_t *api);
/* Draws the rings (only changed LEDs are sent) and shows them. */
void ui_leds(const e1_view_t *v);
/* Draws and presents the OLED (~0.5 ms, blocks). */
void ui_oled(const e1_view_t *v);
/* Retry a leds_show() the previous frame refused. */
void ui_leds_flush(void);

#endif
