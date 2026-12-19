/*
 * Compagnon core: snapshot morph, Random and the preset image
 * (spec/phase6.md). Portable C99, no malloc, no hardware.
 *
 *   e1_perf_init(P, ctl, seed);
 *   e1_perf_service(P, now_ms)              every pass, after the looper
 *   e1_perf_touched(P, ctl, d)              after every hand turn
 *   e1_snap_store / e1_snap_morph / e1_rand_fire ...   commands
 *
 * Members: the knobs of a page with an active dest, not special, without
 * the kind's "not in" flag (E1_CF_NO_SNAP / E1_CF_NO_RANDOM). A SWAP knob
 * takes part with both dests; any other with its one position.
 *
 * Snapshots: each page has A, B (member positions) and a morph position.
 * When the morph position changes and the page has both A and B, every
 * member moves from where it is toward B (position going up) or A (going
 * down), sent as a turn, and is there when the morph is. A member nothing
 * else moved is at A + (B - A) * position all the way; one turned by hand
 * (or by Random, a preset, the host...) doesn't jump back to that: what it
 * is off by shrinks to 0 at the end. Going the other way starts again from
 * where the members are. A page's Snapshot knob (E1_SP_SNAP): its position
 * is the morph position, read every pass, so the looper can record and
 * play it.
 *
 * Random: each member lands within +- rnd_amt % of half its range from
 * where it is, folded back at the ends; with rnd_glide it ramps there, a
 * hand turn taking that knob out of the ramp. A page's Random knob
 * (E1_SP_RAND): its position is the amount (1-200 %).
 *
 * Anchor ramps: push = anchor with a ramp (the knob's, else its page's
 * anc_ramp) goes back to the anchor in that time, linearly, from where it
 * is; E1_RAMPS knobs at once (one more: the oldest lands on its anchor
 * at once, sent, and leaves its place). A hand
 * turn, Random, a morph or a preset takes a knob out of its ramp.
 *
 * P->edited: the scene changed (members, amount, glide): the app marks it
 * unsaved and clears the flag. P->snaps_dirty: A / B changed since
 * snaps.bin was written.
 */
#ifndef E1_PERF_H
#define E1_PERF_H
#include <stdint.h>
#include "ctl.h"
#include "store.h"

enum { E1_KIND_SNAP, E1_KIND_RAND };
#define E1_SNAP_A 1u
#define E1_SNAP_B 2u
#define E1_SNAP_FMT 2u   /* 2: + preset names; 1 (no names) still loads */
#define E1_PRESET_FMT 1u
#define E1_PRESETS 16
#define E1_PAGE_SLOTS (2 * E1_ENCODERS)
#define E1_PNAME_LEN 5   /* a preset's name: a grid cell's 5 characters, NUL-padded */
#define E1_RAMPS 8       /* anchor ramps under way at once */

typedef struct {
    uint16_t ctl, from, to, ms;
    uint32_t t0;
} e1_ramp_t;

/* The morph's way: one page's members since it last started, turned back
 * or found one of them moved. Positions come from from[], not from the
 * last step, so small steps don't add up rounding. */
typedef struct {
    int8_t page;                         /* -1: none, the next step starts one */
    uint8_t up;                          /* toward B */
    uint16_t m;                          /* the morph position it started at */
    uint32_t ms;                         /* the last step */
    uint32_t off;                        /* page slots that weren't on the A-B line there */
    uint16_t from[E1_PAGE_SLOTS];        /* positions there */
    uint16_t seen[E1_PAGE_SLOTS];        /* ... and after the last step */
} e1_way_t;

/* snaps.bin, kept in memory as the file is: header, then the payload.
 * The preset names live here too (format 2): saved with A / B. */
typedef struct {
    uint8_t hdr[E1_FILE_HDR];
    uint8_t set[E1_PAGES];               /* E1_SNAP_A | E1_SNAP_B */
    uint16_t ab[2][E1_SLOTS];            /* A, B: slot positions */
    char names[E1_PRESETS][E1_PNAME_LEN]; /* empty = "P1".."P16" (format 2) */
} e1_snapfile_t;
#define E1_SNAP_PAYLOAD (sizeof(e1_snapfile_t) - E1_FILE_HDR)
#define E1_SNAP_V1_SIZE (sizeof(e1_snapfile_t) - E1_PRESETS * E1_PNAME_LEN) /* format 1: no names */

/* A preset file: header, then every slot's position. */
typedef struct {
    uint8_t hdr[E1_FILE_HDR];
    uint16_t pos[E1_SLOTS];
} e1_presetfile_t;
#define E1_PRESET_PAYLOAD (sizeof(e1_presetfile_t) - E1_FILE_HDR)

typedef struct {
    e1_ctl_t *ctl;
    e1_snapfile_t snaps;
    uint16_t morph[E1_PAGES];            /* 0 (A) .. E1_VMAX (B) */
    uint16_t applied[E1_PAGES];          /* the morph position last applied */
    e1_way_t way;
    uint8_t snaps_dirty, edited;
    int8_t g_page;                       /* Random's glide: the page, -1 if none */
    uint32_t rng;
    uint32_t now_ms, g_t0, g_ms;
    uint32_t g_mask;                     /* page slots still gliding */
    uint16_t g_from[E1_PAGE_SLOTS], g_to[E1_PAGE_SLOTS];
    uint8_t r_mask;                      /* anchor ramps in use */
    e1_ramp_t ramp[E1_RAMPS];
} e1_perf_t;

/* Every morph position at 0 (A), no A / B, nothing gliding. */
void e1_perf_init(e1_perf_t *P, e1_ctl_t *ctl, uint32_t seed, uint32_t now_ms);
/* The scene's mapping changed (editor COMMIT): special knobs take their
 * page's morph position and amount; A / B are kept. */
void e1_perf_remap(e1_perf_t *P);
/* Morphs and glides; returns E1_EV_VALUES if a position moved. */
uint32_t e1_perf_service(e1_perf_t *P, uint32_t now_ms);
/* A hand turned control ctl, dest d: it leaves Random's glide and its
 * anchor ramp. */
void e1_perf_touched(e1_perf_t *P, int ctl, int d);
/* Control ctl's push = anchor, with a ramp: starts it and returns 1. 0:
 * no ramp (none set, already at the anchor, not an anchor push): the
 * caller pushes as before (e1_ctl_push: a jump, sent). */
int e1_anchor_ramp(e1_perf_t *P, int ctl);
/* 1 if control ctl is ramping to its anchor. */
int e1_anchor_ramping(const e1_perf_t *P, int ctl);

/* The page's special knob of a kind (E1_KIND_*): its control, or -1. */
int e1_perf_special(const e1_scene_t *s, int page, int kind);
int e1_perf_member(const e1_scene_t *s, int ctl, int kind);
/* Flips control ctl in / out of kind; the whole page: all in -> none, else all in. */
void e1_perf_toggle(e1_perf_t *P, int ctl, int kind);
void e1_perf_toggle_page(e1_perf_t *P, int page, int kind);

/* Snapshots. which: 0 = A, 1 = B. */
uint32_t e1_snap_store(e1_perf_t *P, int page, int which);
/* A or B from a preset image (every slot's position). */
void e1_snap_from(e1_perf_t *P, int page, int which, const uint16_t *pos);
uint32_t e1_snap_morph(e1_perf_t *P, int page, uint16_t pos);
uint32_t e1_snap_nudge(e1_perf_t *P, int page, int steps); /* 1/128 a step */
uint16_t e1_snap_pos(const e1_perf_t *P, int page);

/* Random. */
uint32_t e1_rand_fire(e1_perf_t *P, int page);
void e1_rand_amount(e1_perf_t *P, int page, int pct);   /* clamped to 1-200 */
void e1_rand_glide(e1_perf_t *P, int page, int tenths); /* clamped to 0-50 */
uint16_t e1_rand_amount_pos(int pct);                   /* the Random knob's position */

/* Presets: every slot's position, and back (special knobs left alone;
 * transmit: every active dest of the scene is forced out). */
void e1_preset_capture(const e1_ctl_t *c, uint16_t *pos);
uint32_t e1_preset_apply(e1_perf_t *P, const uint16_t *pos, int transmit);

/* Files (u16s stored as the CPU has them: little-endian on the E16 and
 * the host). Seal before writing; check after reading len bytes. */
void e1_preset_seal(e1_presetfile_t *f);
int e1_preset_check(const e1_presetfile_t *f, int len);   /* 1 if good */
void e1_snaps_seal(e1_perf_t *P);                          /* P->snaps, as is */
int e1_snaps_check(e1_perf_t *P, int len);                 /* 1 if good, else cleared; format 1: no names */
/* Preset slot's name: n bytes of s (0-5, ASCII 32-126; 0 = back to "P<n>").
 * Marks snaps.bin dirty if it changed. */
void e1_preset_name_set(e1_perf_t *P, int slot, const uint8_t *s, int n);

#endif
