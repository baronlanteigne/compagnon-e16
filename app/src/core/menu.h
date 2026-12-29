/*
 * Compagnon core: editing on the E16 (stock's Edit menu; spec/decisions.md,
 * Dec 11). Hold a knob + tap Shift: a list for that knob.
 *
 *   knob 1 turn    move the cursor; while changing a value, change it
 *                  (Shift held: 1/16 of its range a step; a Live dB
 *                  dest's Min / Max / Anchor: 0.1 dB, Shift 1 dB)
 *   knob 1 tap     open a sub-list (">"), run an action (Copy, Paste,
 *                  Clear, Learn), or start / end changing a value
 *   Shift tap      back: ends a change or a Learn, then up a level; from
 *                  the knob's list it leaves (the app saves)
 *   text screen    labels, titles, the unit: knob n turns character n
 *                  (a label's knobs 11-15: the grid's short label)
 *
 * Lists: the knob (Label, Colour, Special, Dest 1 / 2, Push (+ its CC),
 * Mode, Random / Snapshot membership, Copy / Paste / Clear, Page, Scene),
 * a dest (type, channel, ports, CC / LSB, range, anchor, display + custom
 * from / to / decimals / unit, bipolar, Dest 2's label, Learn: the next CC
 * in sets channel + CC), the page (title, channel, ports, Random amount /
 * glide) and the scene (title, mode, control channel, Auto Transmit, page
 * SysEx, LED levels, screensaver, status SysEx). Rows that don't apply are
 * hidden (a special knob's dests, an off dest's fields, ...).
 *
 * Edits land in the scene at once and keep it valid (e1_scene_sanitize()
 * finds nothing), by the editor's rules: a type change rescales the range,
 * a paired LSB follows its MSB, bipolar puts the anchor in the middle, one
 * Snapshot / Random knob a page, a new CC push gets a free CC. The menu
 * sends nothing; the app remaps after each change (mapped) and saves on
 * leaving (changed).
 */
#ifndef E1_MENU_H
#define E1_MENU_H
#include <stdint.h>
#include "model.h"

enum { E1_MN_KNOB, E1_MN_DEST, E1_MN_PAGE, E1_MN_SCENE, E1_MN_TEXT };
/* What a tap did, for the app's flash. */
enum { E1_MN_NOTHING, E1_MN_OPENED, E1_MN_EDITING, E1_MN_EDITED, E1_MN_COPIED, E1_MN_PASTED,
       E1_MN_NO_CLIP, E1_MN_CLEARED, E1_MN_LEARNING, E1_MN_LEARN_OFF };
/* The text screen's text. */
enum { E1_TX_LABEL, E1_TX_LABEL2, E1_TX_UNIT, E1_TX_PAGE, E1_TX_SCENE };
#define E1_MENU_ROWS 6       /* rows on the OLED under the header */
#define E1_MENU_NAME 12      /* e1_menu_row()'s buffers */
#define E1_MENU_VALUE 14
#define E1_MENU_TITLE 28
#define E1_PALETTE_N 69      /* the editor's LED_PALETTE: 16 hues x 4 saturations, 5 greys */

typedef struct {
    e1_scene_t *s;
    int ctl;                  /* the knob edited */
    uint8_t level, dest;      /* E1_MN_*; the dest shown (E1_MN_DEST, its text) */
    uint8_t cur, top;         /* the cursor (a shown row), the first row on screen */
    uint8_t editing;          /* knob 1 changes the cursor's value */
    uint8_t up_cur[2];        /* back: the cursor in the knob's list, in a sub-list */
    uint8_t text, text_from;  /* E1_TX_*, the level it came from */
    int8_t text_pos;          /* the character last turned (knob), -1 none */
    uint8_t learn;            /* Learn: waiting for a CC */
    uint8_t changed;          /* the scene changed: save on leaving */
    uint8_t mapped;           /* ... since the app last looked (it clears it) */
    uint8_t has_clip;
    e1_control_t clip;        /* Copy's */
} e1_menu_t;

extern const uint8_t e1_palette[E1_PALETTE_N][3];

/* Opens the knob's list (keeps the clipboard). */
void e1_menu_open(e1_menu_t *m, e1_scene_t *s, int ctl);
void e1_menu_turn(e1_menu_t *m, int steps, int coarse);
int e1_menu_tap(e1_menu_t *m);  /* E1_MN_* */
int e1_menu_back(e1_menu_t *m); /* 1: leave the menu */
/* The text screen: knob 0.. turned. */
void e1_menu_text_turn(e1_menu_t *m, int knob, int steps);
/* Learn: a MIDI message in; 1 if it was the CC waited for (taken). */
int e1_menu_learn(e1_menu_t *m, const uint8_t *msg, int len);

/* For drawing. Rows: the shown items of the level (0 on the text screen). */
int e1_menu_rows(const e1_menu_t *m);
void e1_menu_row(const e1_menu_t *m, int row, char *name, char *val);
void e1_menu_title(const e1_menu_t *m, char *buf);
/* The text screen's field f (0, 1; 1: the label's short label): its
 * characters (NUL-padded, not terminated when full) and length, 0 if none. */
const char *e1_menu_text(const e1_menu_t *m, int f, int *len);
#endif
