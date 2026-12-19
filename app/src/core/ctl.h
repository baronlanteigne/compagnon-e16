/*
 * Compagnon core: the controller. Live positions, turns and pushes, linked
 * destinations, MIDI feedback, page selection and Auto Transmit.
 *
 * Portable C99, no malloc, no hardware. The app and the host tests drive
 * it the same way:
 *
 *   e1_ctl_init(c, scene);
 *   e1_ctl_midi_in(c, bytes, len);       every received short message
 *   e1_ctl_turn / e1_ctl_push / e1_ctl_set_page ...
 *   e1_out_service(o, c, now, write, ctx) sends what's owed (out.h)
 *
 * Slots: destination d of control c is slot c * 2 + d. Each slot has a
 * position 0..E1_VMAX. A control whose push is SWAP keeps one position per
 * destination and turns move the active one; any other control has one
 * knob position that both destinations follow (both slots hold it).
 *
 * Linked destinations: active slots with the same destination key (type,
 * resolved channel, CC number(s)) form a ring, on one page or across
 * pages. When one slot's output value changes, every other slot in its
 * ring takes that output value too (mapped back through its own min/max),
 * without sending: the one message already set the receiver.
 *
 * Feedback: an incoming CC that matches a slot's destination sets the
 * slot (and with it its ring) to the received value and records it as
 * what the receiver has, so it is never sent back. CC14 pairs: the MSB
 * sets the high 7 bits (and clears the low 7 unless the scene's byte order
 * is LSB first), the LSB the low 7.
 *
 * Known values: known[slot] is the output value the receiver last got
 * (sent or received), 0xFFFF if unknown; out.c only sends a slot whose
 * output value differs from it, or one marked forced (Auto Transmit).
 */
#ifndef E1_CTL_H
#define E1_CTL_H
#include <stdint.h>
#include "model.h"
#include "accel.h"

#define E1_UNKNOWN 0xFFFFu
#define E1_BITWORDS ((E1_SLOTS + 31) / 32)

/* Event flags returned by the calls below, for the app. */
#define E1_EV_PAGE 1u     /* the page changed: broadcast it */
#define E1_EV_SCENE 2u    /* a scene was asked for (Bank Select): e1_ctl_t.scene_req */
#define E1_EV_VALUES 4u   /* positions changed (redraw) */
#define E1_EV_REMOTE 8u   /* a control CC (E1_REMOTE_FIRST..LAST on the control channel): remote_cc / remote_val */

/* CCs on the control channel (the scene's pc_channel) that are commands,
 * never feedback (spec/midi-control.md). */
#define E1_REMOTE_FIRST 102
#define E1_REMOTE_LAST 117
#define E1_STEP_TURN 4    /* Steps: encoder steps a state */

typedef struct {
    e1_scene_t *scene;
    uint8_t page;                     /* 0..E1_PAGES-1 */
    uint8_t active[E1_CONTROLS];      /* SWAP controls: the active dest, 0/1; CC_TOG: on */
    uint16_t pos[E1_SLOTS];
    uint16_t known[E1_SLOTS];
    uint16_t link_next[E1_SLOTS];     /* ring of slots sharing a destination; self if none */
    uint32_t dirty[E1_BITWORDS];      /* slot owes a send (if changed) */
    uint32_t force[E1_BITWORDS];      /* ... even if unchanged */
    uint32_t moved[E1_BITWORDS];      /* slot moved by anything but MIDI feedback; the morph clears it (perf.c) */
    uint8_t fb_hi[E1_SLOTS], fb_lo[E1_SLOTS]; /* CC14 feedback halves */
    e1_accel_t acc[E1_ENCODERS];
    int8_t step_acc[E1_ENCODERS];     /* Steps: encoder steps toward the next state */
    uint8_t bank;                     /* last Bank Select on the PC channel */
    uint8_t scene_req;                /* the scene asked for */
    uint8_t remote_cc, remote_val;    /* the last control CC (E1_EV_REMOTE) */
} e1_ctl_t;

/* Starts on page 0, every slot at its anchor, nothing owed or known. */
void e1_ctl_init(e1_ctl_t *c, e1_scene_t *scene);
/* The mapping changed: rebuild the rings, forget what the receivers have. */
void e1_ctl_remap(e1_ctl_t *c);

/* Encoder enc (0-15) on the current page turned steps at now_ms. Returns
 * E1_EV_VALUES if a position moved. */
uint32_t e1_ctl_turn(e1_ctl_t *c, int enc, int steps, uint32_t now_ms);
/* Encoder enc pushed (a tap): SWAP flips the active dest; ANCHOR sets the
 * position to the anchor and sends it. */
uint32_t e1_ctl_push(e1_ctl_t *c, int enc);
/* A CC push (E1_PUSH_CC_*) pressed, control ctl: fills msg (Bn cc v; a
 * toggle flips its state, kept in active[]) and returns the ports to send
 * it on; -1 if ctl's push isn't a CC. A momentary's release (v 0) is the
 * caller's: it holds the message, so a page or scene change can't lose it. */
int e1_ctl_push_cc(e1_ctl_t *c, int ctl, uint8_t msg[3]);
/* Sets a control's slot to an output value as if turned there (SysEx,
 * tests). d = -1: the active / shared destination. */
uint32_t e1_ctl_set_out(e1_ctl_t *c, int ctl, int d, uint16_t out);

/* Sets a slot's position (the looper): as a hand would, without
 * acceleration; d is ignored unless the control is SWAP. E1_EV_VALUES if
 * it moved, else 0. */
uint32_t e1_ctl_set_pos(e1_ctl_t *c, int ctl, int d, uint16_t pos);
/* Switch page (0-based). Nothing happens if it's the current one (returns
 * 0); otherwise E1_EV_PAGE, and with the scene's tx_page every active slot
 * of the new page is forced out. */
uint32_t e1_ctl_set_page(e1_ctl_t *c, int page);
/* Force every active slot of the current page out (Auto Transmit). */
void e1_ctl_transmit_page(e1_ctl_t *c);
/* ... of every page (a preset load). */
void e1_ctl_transmit_all(e1_ctl_t *c);

/* A received short message (status first, running status filled in).
 * Feedback CCs, Bank Select + Program Change and the control CCs on the
 * scene's control channel (pc_channel). */
uint32_t e1_ctl_midi_in(e1_ctl_t *c, const uint8_t *msg, int len);

/* The slot an encoder shows: the active dest of SWAP controls, else 0. */
int e1_ctl_shown_dest(const e1_ctl_t *c, int ctl);

/* Bit helpers (exposed for out.c and tests). */
static inline int e1_bit(const uint32_t *w, int i) { return (int)((w[i >> 5] >> (i & 31)) & 1u); }
static inline void e1_bit_set(uint32_t *w, int i) { w[i >> 5] |= 1u << (i & 31); }
static inline void e1_bit_clr(uint32_t *w, int i) { w[i >> 5] &= ~(1u << (i & 31)); }

#endif
