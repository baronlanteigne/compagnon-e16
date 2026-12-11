/*
 * Compagnon core: the external-control SysEx protocol (spec v0, "External
 * control"), for TouchDesigner and any other host.
 *
 * Every message:  F0 7D 45 31 <cmd> <data...> F7
 *   7D      the non-commercial manufacturer ID
 *   45 31   "E1": this firmware (Swell is 7D 53 57; other 7D traffic is ignored)
 *   data    bytes 0-127. Every index is 0-based (scene 0-15, page 0-11,
 *           control 0-15 on the current page, preset slot 0-15).
 *
 * Host -> E16:
 *   01 PRESET_LOAD   slot [, target]           target 0 values (default),
 *                                              1 snapshot A, 2 B (phase 6)
 *   02 PRESET_STORE  slot                      (phase 6; writes flash)
 *   03 SAVE          -                         saves the scene (labels and
 *                                              colours set by 30/31 too)
 *                                              and snaps.bin
 *   10 CAPTURE       0 off, 1 on, 2 toggle     (phase 3)
 *   11 PLAY          0 stop, 1 play, 2 toggle  (phase 3)
 *   12 CLEAR         control 0-15, 7F = all    (phase 3)
 *   13 SNAP_STORE    0 A, 1 B                  current page (phase 6)
 *   14 RANDOM        -                         current page (phase 6)
 *   15 RAND_AMOUNT   lo, hi: 1-200 %           lo | hi << 7 (phase 6)
 *   16 MORPH         0-127 (A .. B)            current page (phase 6)
 *   20 SCENE         scene 0-15
 *   21 PAGE          page 0-11
 *   30 LABEL         control 0-15, then 0-10 ASCII bytes 32-126
 *   31 COLOUR        control 0-15, R, G, B (0-127 each)
 *   32 PRESET_NAME   slot 0-15, then 0-5 ASCII bytes 32-126 (none = back
 *                                              to "P<n>"; saved in snaps.bin
 *                                              by SAVE and on leaving)
 *   7E STATE_REQ     -
 *
 * E16 -> host:
 *   60 STATE  scene, page, preset (7F = none), capture 0/1, playing 0/1,
 *             unsaved 0/1, edits 0-127 (counts the scene's changes made on
 *             the E16 itself: its Edit menu, LABEL / COLOUR; wraps; builds
 *             before Dec 11 send 6 bytes); on every change of one of them
 *             and as the reply to 7E (the scene's state_ask: only as the
 *             reply to 7E)
 *   70 ACK    cmd, err: the reply to every host command, 7E included (sent
 *             before its STATE). err: 0 OK, 1 BAD_MSG, 2 BAD_CMD, 3 BAD_ARG,
 *             4 NOT_YET (a later phase), 5 NOT_STAGED, 6 BAD_BLOB,
 *             7 BUSY (the flash's erase budget: the save is retried until
 *             it's done; STATE's unsaved says when), 8 IO (the save failed)
 *
 * Editor commands (editor/index.html), payloads packed 7-in-8 (each group
 * of up to 7 raw bytes is preceded by a byte holding their top bits, bit i
 * for byte i; n raw bytes -> n + ceil(n / 7)); numbers little-endian. The
 * blob is the scene file's (store.h). The editor sends one request and
 * waits for its reply.
 *   40 HELLO   -                    -> 40: proto u8 (1), format u16,
 *                                      blob size u16, pages u8, encoders u8,
 *                                      label len u8, scene u8, unsaved u8,
 *                                      name "compagnon" (to the end;
 *                                      builds before Dec 8: 8 bytes)
 *   41 READ    offset u16, len u8   -> 41: offset u16, data[len]
 *              (len 1-128; the scene as it is now; cancels a staged write)
 *   42 WRITE   offset u16, data     -> ACK: into a staging copy, in whole
 *              128-byte chunks (offset a multiple of 128, the last one short)
 *   43 COMMIT  -                    -> ACK after the save: every chunk
 *              written since the last READ or COMMIT replaces the scene
 *
 * Pacing: the launcher holds one incoming SysEx at a time and drops a
 * second that arrives before the app has read the first, so a host sends a
 * command, waits for its ACK (or ~50 ms), then sends the next.
 *
 * Legacy page message (the knobOxPages Lua script's, byte for byte):
 *   F0 7D 01 <page> F7   page 1-12 (1-based, as OXI's Lua API)
 * sent on every page change and once at start.
 */
#ifndef E1_PROTO_H
#define E1_PROTO_H
#include <stdint.h>

#define E1_SX_ID0 0x7D
#define E1_SX_ID1 0x45
#define E1_SX_ID2 0x31
#define E1_PROTO_MAX 160  /* the longest message either way, F0..F7 */
#define E1_PROTO_CHUNK 128
#define E1_PROTO_VER 1
#define E1_NO_PRESET 0x7F

enum {
    E1_CMD_PRESET_LOAD = 0x01, E1_CMD_PRESET_STORE = 0x02, E1_CMD_SAVE = 0x03,
    E1_CMD_CAPTURE = 0x10, E1_CMD_PLAY = 0x11, E1_CMD_CLEAR = 0x12,
    E1_CMD_SNAP_STORE = 0x13, E1_CMD_RANDOM = 0x14, E1_CMD_RAND_AMOUNT = 0x15, E1_CMD_MORPH = 0x16,
    E1_CMD_SCENE = 0x20, E1_CMD_PAGE = 0x21,
    E1_CMD_LABEL = 0x30, E1_CMD_COLOUR = 0x31, E1_CMD_PRESET_NAME = 0x32,
    E1_CMD_HELLO = 0x40, E1_CMD_READ = 0x41, E1_CMD_WRITE = 0x42, E1_CMD_COMMIT = 0x43,
    E1_CMD_STATE = 0x60, E1_CMD_ACK = 0x70, E1_CMD_STATE_REQ = 0x7E,
};
enum { E1_OK, E1_ERR_BAD_MSG, E1_ERR_BAD_CMD, E1_ERR_BAD_ARG, E1_ERR_NOT_YET, E1_ERR_NOT_STAGED,
       E1_ERR_BAD_BLOB, E1_ERR_BUSY, E1_ERR_IO };

typedef struct {
    uint8_t cmd;
    uint8_t n;          /* data bytes (7-bit, as received) */
    uint8_t data[250];
} e1_cmd_t;

typedef struct {
    uint8_t scene, page, preset, capture, playing, unsaved, edits;
} e1_state_t;

/* A received SysEx (F0 ... F7, complete). Returns 0 if it isn't ours
 * (ignore it), 1 with *cmd filled if it's a well-formed command, or -err
 * (E1_ERR_*) if it's ours but malformed or unknown (*cmd.cmd says which,
 * 0 if even that is missing): answer with an ACK carrying err. Checks the
 * data length and ranges of every command. */
int e1_proto_parse(const uint8_t *msg, int len, e1_cmd_t *cmd);

/* Message builders: write into out (>= E1_PROTO_MAX), return the length. */
int e1_proto_ack(uint8_t *out, uint8_t cmd, uint8_t err);
int e1_proto_state(uint8_t *out, const e1_state_t *st);
int e1_proto_page_legacy(uint8_t *out, int page0);
/* A message whose payload is raw bytes packed 7-in-8 (editor replies). */
int e1_proto_packed(uint8_t *out, int cap, uint8_t cmd, const uint8_t *raw, int n);

/* 7-in-8 packing: the encoded / decoded length, or -1 if it doesn't fit
 * cap (decode: or a byte has its top bit set). */
int e1_pack7(const uint8_t *raw, int n, uint8_t *out, int cap);
int e1_unpack7(const uint8_t *enc, int n, uint8_t *out, int cap);

#endif
