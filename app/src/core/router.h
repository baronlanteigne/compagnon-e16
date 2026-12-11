/*
 * Compagnon core: the command router (spec v0, "Architecture"). SysEx
 * commands and on-device gestures end up in the same calls, so TouchDesigner
 * and the knobs drive the same code.
 *
 * One scene. The looper's commands need r->loop, snapshots and Random
 * r->perf (set by the app after init; NOT_YET without). Presets read and
 * write files: the app handles 01 / 02 and CC 104-107 / 113 itself (the
 * router answers NOT_YET and ignores those CCs).
 *
 * The app, each pass:
 *   r = e1_proto_parse(msg, ...)          for each received SysEx
 *   err = r < 0 ? -r : e1_router_cmd(rt, &cmd)  if r != 0; send ACK(cmd, err)
 *   e1_router_events(rt, ev)              with every ctl event (control
 *                                         CCs included: E1_EV_REMOTE)
 *   if (e1_router_state_due(rt, &st))     send STATE, then e1_router_state_sent
 *   if (rt->bcast_due)                    send the legacy page message
 */
#ifndef E1_ROUTER_H
#define E1_ROUTER_H
#include <stdint.h>
#include "ctl.h"
#include "loop.h"
#include "perf.h"
#include "proto.h"

typedef struct {
    e1_ctl_t *ctl;
    e1_looper_t *loop;    /* the app's, or 0 */
    e1_perf_t *perf;      /* the app's, or 0 */
    uint8_t scene;        /* the current scene */
    uint8_t scenes;       /* how many there are (1 in phase 2) */
    uint8_t preset;       /* last loaded / stored, E1_NO_PRESET if none */
    uint8_t edited;       /* the scene changed (label, colour): the app marks it unsaved */
    uint8_t unsaved;      /* the app's: the scene differs from its file (STATE reports it) */
    uint8_t edits;        /* the app's: counts changes to the scene made on the E16 (STATE) */
    uint8_t bcast_due;    /* the legacy page message is owed */
    uint8_t state_forced; /* a STATE is owed even if unchanged (7E) */
    uint8_t state_valid;  /* last_sent holds what the host has */
    e1_state_t last_sent;
} e1_router_t;

void e1_router_init(e1_router_t *r, e1_ctl_t *ctl);
/* Apply a well-formed command; returns its ACK's err. */
uint8_t e1_router_cmd(e1_router_t *r, const e1_cmd_t *cmd);
/* React to ctl events (E1_EV_*): a page change owes the broadcast; a
 * control CC runs its command on the current page (spec/midi-control.md;
 * value 1-127, 0 does nothing, except 115):
 *   102 / 103 store snapshot A / B   108 Random
 *   109 capture toggle   110 play toggle   111 clear every loop
 *   112 Random amount +-1 %   114 morph +-1/128 (relative: 1-63 up,
 *   65-127 down)   115 morph position 0-127
 * Returns E1_EV_VALUES if positions moved. 104-107, 113 (presets) and
 * 116 / 117 (Snapshot / Random knob held, 0 = let go): the app's. */
uint32_t e1_router_events(e1_router_t *r, uint32_t ev);
/* The current state; 1 if it should be sent (changed, or asked for). */
int e1_router_state_due(e1_router_t *r, e1_state_t *st);
void e1_router_state_sent(e1_router_t *r, const e1_state_t *st);

#endif
