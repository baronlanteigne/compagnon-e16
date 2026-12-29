/*
 * Compagnon core: the data model. A scene of 12 pages x 16 controls, each with
 * two destinations and a push action (spec v0, "Data model").
 *
 * Portable C99: <stdint.h> only, no malloc, no hardware.
 *
 * Positions: every destination's value is held as a 14-bit position
 * 0..E1_VMAX regardless of its output type; out.c maps a position onto the
 * destination's min..max in output units (0-127 or 0-16383).
 */
#ifndef E1_MODEL_H
#define E1_MODEL_H
#include <stdint.h>

#define E1_PAGES 12
#define E1_ENCODERS 16
#define E1_CONTROLS (E1_PAGES * E1_ENCODERS) /* control c = page * 16 + encoder */
#define E1_DESTS 2
#define E1_SLOTS (E1_CONTROLS * E1_DESTS)    /* slot s = c * 2 + d */
#define E1_LABEL_LEN 10                      /* NUL-padded, not terminated when full */
#define E1_ABBR_LEN 5                        /* the OLED grid's short label, padded the same way */
#define E1_VMAX 16383u

/* Destination types (phase 2: CC only; relative CC, NRPN, PC... later). */
enum { E1_T_OFF, E1_T_CC7, E1_T_CC14, E1_T_COUNT };

/* Output port mask bits (also out.c's port numbers 0..2). */
#define E1_PORT_TRS1 1u
#define E1_PORT_TRS2 2u
#define E1_PORT_USB 4u
#define E1_PORT_ALL 7u

/* Push actions. SWAP: push flips Dest 1 / Dest 2, each keeps its own
 * position. Otherwise both destinations follow the one knob position.
 * NEXT: the next state of a Steps knob (wraps to the first); on a knob
 * without steps, min <-> max. CC_MOM / CC_TOG: the push sends a CC of its
 * own (push_cc on push_route's channel and ports), at press: momentary 127
 * while held, 0 at release; toggle 127 and 0 in turn. Not on special knobs. */
enum { E1_PUSH_NONE, E1_PUSH_SWAP, E1_PUSH_ANCHOR, E1_PUSH_NEXT, E1_PUSH_CC_MOM, E1_PUSH_CC_TOG, E1_PUSH_COUNT };
#define E1_PUSH_IS_CC(p) ((p) == E1_PUSH_CC_MOM || (p) == E1_PUSH_CC_TOG)
/* push_route: channel (0 = the page's, 1-16) in bits 0-4, ports (E1_PORT_*
 * mask, 0 = the page's) in bits 5-7. */
#define E1_ROUTE(ch, ports) ((uint8_t)((ch) | (ports) << 5))
#define E1_ROUTE_CH(r) ((uint8_t)((r) & 31u))
#define E1_ROUTE_PORTS(r) ((uint8_t)((r) >> 5))

/* Value display. 127 / 100 / 1000 / 9999 scale the position; CUSTOM shows
 * disp_lo..disp_hi with disp_dec decimals and the unit; RAW is the output
 * value; LIVEDB the output value as Ableton Live's volume fader shows it
 * (e1_livedb()). (Format 1's 4 was "bipolar", now the E1_DF_BIPOLAR flag.) */
enum { E1_DISP_127, E1_DISP_100, E1_DISP_1000, E1_DISP_9999, E1_DISP_CUSTOM, E1_DISP_ONOFF,
       E1_DISP_RAW, E1_DISP_LIVEDB, E1_DISP_COUNT };

/* Destination display flags. BIPOLAR: the ring fills from its centre, and
 * the scaled displays count from the middle (0-100 shows -50..+50). */
#define E1_DF_BIPOLAR 1u
#define E1_UNIT_LEN 3      /* CUSTOM's unit: NUL-padded, not terminated when full */
#define E1_VALUE_LEN 12    /* e1_value_text()'s buffer */

/* LED levels: perceptual percent (level = cap * (pct / 100)^2). */
#define E1_LED_CAP 85u     /* the launcher's per-channel limit */
#define E1_LED_DEFAULT 75u /* ~48 of 85 */
#define E1_BG_DEFAULT 29u  /* of the lit level: ~1/12 */

/* Encoder modes, stock's names. SCENE = follow the scene's mode. */
/* Fine1-3 aren't stock modes (accel.h); after SCENE so stored values stay.
 * FINE2 is 11 (the first Fine, before there were three). STEPS + n - 2:
 * Steps, n states (2..E1_STEPS_MAX), a knob's only (not the scene's). */
#define E1_STEPS_MAX 16
enum { E1_ACC_DIV8, E1_ACC_DIV4, E1_ACC_DIV2, E1_ACC_ACC0, E1_ACC_ACC1, E1_ACC_ACC2, E1_ACC_ACC3,
       E1_ACC_LSP2, E1_ACC_LSP4, E1_ACC_LSP6, E1_ACC_SCENE, E1_ACC_FINE2, E1_ACC_FINE1, E1_ACC_FINE3,
       E1_ACC_STEPS, E1_ACC_COUNT = E1_ACC_STEPS + E1_STEPS_MAX - 1 };
#define E1_ACC_IS_FINE(m) ((m) >= E1_ACC_FINE2 && (m) <= E1_ACC_FINE3)

typedef struct {
    uint8_t type;     /* E1_T_* */
    uint8_t channel;  /* 0 = the page's channel, else 1-16 */
    uint8_t ports;    /* 0 = the page's ports, else E1_PORT_* mask */
    uint8_t number;   /* CC7: the CC; CC14: the MSB's CC (standard: 0-31) */
    uint8_t number2;  /* CC14: the LSB's CC (standard: number + 32; any CC works) */
    uint8_t display;  /* E1_DISP_* */
    uint16_t min;     /* output units; min > max is allowed (inverted) */
    uint16_t max;
    uint16_t anchor;  /* output units: the push's Set to Anchor value */
    uint8_t dflags;   /* E1_DF_* */
    uint8_t disp_dec; /* CUSTOM: decimals, 0-3 */
    int16_t disp_lo;  /* CUSTOM: shown at the bottom of the range (in 10^-dec units) */
    int16_t disp_hi;  /* ... and at the top; lo > hi is allowed */
    char unit[E1_UNIT_LEN];
    uint8_t ramp;     /* dest[0]'s only: the knob's anchor ramp, E1_RAMP_PAGE (0) = the page's, n = (n - 1) / 10 s
                       * (in what was struct padding: costs no RAM) */
} e1_dest_t;

/* Looper settings (e1_scene_t). */
enum { E1_LM_NOSYNC, E1_LM_FREE, E1_LM_FIXED, E1_LM_COUNT };
enum { E1_LQ_BAR, E1_LQ_BEAT, E1_LQ_PHRASE, E1_LQ_COUNT };
enum { E1_SM_WRAP, E1_SM_TAIL, E1_SM_COUNT };
#define E1_LOOP_LEN_DEFAULT 16u   /* beats: 4 bars */
#define E1_LOOP_LEN_MAX 64u       /* 16 bars */
#define E1_STIME_DEFAULT 25u      /* 0.25 s */
#define E1_STIME_MAX 100u
#define E1_BPM_DEFAULT 1200u
#define E1_BPM_MIN 400u
#define E1_BPM_MAX 3000u

/* Control flags (format 4; 0 = in both, the stock default). */
#define E1_CF_NO_RANDOM 1u /* left out of the page's Random */
#define E1_CF_NO_SNAP 2u   /* left out of the page's snapshots */

/* Special knobs (spec/phase6.md): send no MIDI; their position is the
 * page's morph position (SNAP) or its Random amount (RAND). */
enum { E1_SP_NONE, E1_SP_SNAP, E1_SP_RAND, E1_SP_COUNT };

#define E1_SSAVER_DEFAULT 10u     /* minutes */
#define E1_SSAVER_MAX 60u
#define E1_RND_AMT_DEFAULT 100u   /* % */
#define E1_RND_AMT_MAX 200u
#define E1_RND_GLIDE_MAX 50u      /* 0.1 s units: 5 s */
#define E1_RAMP_MAX 50u           /* anchor ramp, 0.1 s units: 5 s */
#define E1_RAMP_PAGE 0u           /* a knob's ramp: the page's */
/* Knob k's anchor ramp in ms: its own, or its page's. */
#define E1_KNOB_RAMP(s, c) (100u * ((s)->ctl[c].dest[0].ramp ? (s)->ctl[c].dest[0].ramp - 1u \
                                                             : (s)->page[(c) / E1_ENCODERS].anc_ramp))

typedef struct {
    e1_dest_t dest[E1_DESTS];
    char label[E1_LABEL_LEN];
    uint8_t rgb[3];   /* design colour 0-255; the UI scales it to the LED limit */
    uint8_t push;     /* E1_PUSH_* */
    uint8_t accel;    /* E1_ACC_* */
    uint8_t flags;    /* E1_CF_* */
    char label2[E1_LABEL_LEN]; /* shown while a SWAP control is on Dest 2; empty = label */
    uint8_t special;  /* E1_SP_* */
    char abbr[E1_ABBR_LEN];    /* the OLED grid's label (format 5); empty = label's first characters */
    uint8_t push_cc;  /* E1_PUSH_CC_*: the CC */
    uint8_t push_route;        /* ... its channel and ports: E1_ROUTE() */
    char abbr2[E1_ABBR_LEN];   /* the grid's label while a SWAP knob is on Dest 2 (format 6); empty = label2's start */
} e1_control_t;

typedef struct {
    char title[E1_LABEL_LEN];
    uint8_t channel;  /* 1-16 */
    uint8_t ports;    /* E1_PORT_* mask */
    uint8_t rnd_amt;  /* Random amount, % 1-200 */
    uint8_t rnd_glide;/* Random glide, 0.1 s units 0-50 */
    uint8_t anc_ramp; /* push = anchor: the ramp back, 0.1 s units 0-50 (knobs can have their own) */
} e1_page_t;

typedef struct {
    char title[E1_LABEL_LEN];
    uint8_t accel;          /* E1_ACC_* except SCENE */
    uint8_t tx_entry;       /* Auto Transmit on scene entry */
    uint8_t tx_page;        /* ... on page switch */
    uint8_t tx_preset;      /* ... on preset load */
    uint8_t pc_channel;     /* PC receive channel: 0 off, 1-16 */
    uint8_t bcast_ports;    /* legacy page message F0 7D 01 <page> F7: port mask, 0 = off */
    uint8_t led_level;      /* lit LEDs: perceptual %, 1-100 */
    uint8_t bg_level;       /* the unlit track: perceptual % of the lit level, 0-100 */
    /* the looper (spec/looper.md): read when a recording starts */
    uint8_t loop_mode;      /* E1_LM_* */
    uint8_t loop_quant;     /* E1_LQ_*: Free Sync bar / beat, Fixed Sync bar / phrase */
    uint8_t loop_len;       /* Fixed Sync length in beats, 1-64 */
    uint8_t loop_odub;      /* Fixed Sync overdub, 0 / 1 */
    uint8_t loop_stime;     /* smoothing at the loop point, 10 ms units: 0 off, 1-100 */
    uint8_t loop_smode;     /* E1_SM_* */
    uint16_t bpm_x10;       /* internal tempo, 400-3000 (40-300 BPM) */
    uint8_t ssaver;         /* screensaver after this many minutes untouched, 0 = off */
    uint8_t state_ask;      /* 1: STATE (60) only as the reply to 7E, none on changes */
    e1_page_t page[E1_PAGES];
    e1_control_t ctl[E1_CONTROLS];
} e1_scene_t;

/* The resolved channel (0-15) and ports of a destination. */
uint8_t e1_dest_channel(const e1_scene_t *s, int c, int d);
uint8_t e1_dest_ports(const e1_scene_t *s, int c, int d);
/* A CC push's resolved channel (0-15) and ports. */
uint8_t e1_push_channel(const e1_scene_t *s, int c);
uint8_t e1_push_ports(const e1_scene_t *s, int c);
/* The control's encoder mode with SCENE resolved. */
uint8_t e1_ctl_accel(const e1_scene_t *s, int c);

/* Steps: the range in n equal zones, state i (0..n-1) sends the value at
 * i / (n - 1) of min..max. e1_ctl_steps: control c's n, 0 if not Steps
 * (a special knob never is). */
int e1_ctl_steps(const e1_scene_t *s, int c);
int e1_step_of(int n, uint16_t pos);       /* pos -> state */
uint16_t e1_step_pos(int n, int state);    /* state -> its position */
/* pos as control c sends and shows it: a Steps knob's on its state. */
uint16_t e1_ctl_snap(const e1_scene_t *s, int c, uint16_t pos);
/* 1 if destination d of control c sends anything. */
int e1_dest_active(const e1_scene_t *s, int c, int d);

/* The output range's top: 127 or 16383. */
uint16_t e1_type_max(uint8_t type);

/* Position -> output units, rounded to nearest (min > max works). */
uint16_t e1_pos_to_out(const e1_dest_t *d, uint16_t pos);
/* Output units -> position, rounded, clamped to 0..E1_VMAX. A value
 * outside min..max clamps to the nearer end; min == max gives 0. */
uint16_t e1_out_to_pos(const e1_dest_t *d, uint16_t out);

/* Ableton Live's volume fader (a track's or the main one, mapped over its
 * full range): CC value -> tenths of a dB, -700..60; value 0 is -inf (it
 * gives -700 too). */
#define E1_LIVEDB_MIN (-700)
#define E1_LIVEDB_MAX 60
int e1_livedb(uint8_t type, uint16_t out);
/* Tenths of a dB -> the nearest CC value; -70 dB and below: 0, -inf. */
uint16_t e1_livedb_out(uint8_t type, int db10);
/* "-inf", "-12.3dB", "+6.0dB" to buf (E1_VALUE_LEN), returns its length. */
int e1_livedb_text(uint8_t type, uint16_t out, char *buf);

/* The value as the display mode shows it: 127 / 100 / 1000 / 9999 scale
 * the position (signed around the middle when bipolar: -64..+63 for 127);
 * CUSTOM disp_lo..disp_hi plus unit; ONOFF "off"/"on"; RAW output units;
 * LIVEDB e1_livedb_text() of the output value.
 * Writes a NUL-terminated string (< E1_VALUE_LEN bytes) to buf, returns
 * its length. */
int e1_value_text(const e1_dest_t *d, uint16_t pos, char *buf);

/* Clamp every field into range; returns the number of fields changed. */
int e1_scene_sanitize(e1_scene_t *s);
/* A blank scene: 12 pages on channels 1-12, USB, CC7 1-16 per page. */
void e1_scene_default(e1_scene_t *s);
/* Encoder e's knob in the default scene (the editor's New, the E16's Clear). */
void e1_control_default(e1_control_t *k, int e);

#endif
