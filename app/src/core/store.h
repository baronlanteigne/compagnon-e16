/*
 * Compagnon core: the scene file and blob formats, and the safe-save pair.
 *
 * Blob (what the editor reads and writes, E1_BLOB_SIZE bytes, format
 * E1_FMT_VERSION; multi-byte numbers little-endian; reserved bytes 0):
 *
 *   0     scene, 32 B:  title[10], accel, tx_entry, tx_page, tx_preset,
 *                       reserved (format 1-2: CC14 byte order, now always
 *                       MSB first), pc_channel, bcast_ports, led_level,
 *                       bg_level, loop_mode, loop_quant, loop_len,
 *                       loop_odub, loop_stime, loop_smode, bpm_x10 u16,
 *                       ssaver (minutes, 0 off; format 4), state_ask (1:
 *                       STATE only when asked; Dec 10, was reserved 0),
 *                       reserved[3]
 *                       (the looper's bytes are 0 in files from before
 *                       phase 3: loop_len 0 and bpm_x10 0 read as their
 *                       defaults)
 *   32    pages, 12 x 16 B: title[10], channel, ports, rnd_amt (0 = 100),
 *                       rnd_glide (format 4), anc_ramp (Dec 13, was
 *                       reserved 0), reserved
 *   224   controls, 192 x 85 B (control c = page * 16 + encoder):
 *           +0   dest 1, 24 B: type, channel, ports, number, number2,
 *                display, min u16, max u16, anchor u16, dflags, disp_dec,
 *                disp_lo i16, disp_hi i16, unit[3], reserved[3]
 *                (dest 1's reserved[3]: the CC push's CC, channel (0 =
 *                the page's), ports (0 = the page's); Dec 11, 0 before)
 *                (dest 2's reserved[0]: the knob's anchor ramp, 0 = the
 *                page's, n = (n - 1) / 10 s; Dec 13, 0 before)
 *           +24  dest 2, the same
 *           +48  label[10]   +58 rgb[3]   +61 push   +62 accel   +63 flags
 *           +64  label2[10]  +74 special (format 4)  +75 abbr[5] (format 5)
 *           +80  abbr2[5] (format 6: Dest 2's short label)
 *           flags (format 4): E1_CF_NO_RANDOM, E1_CF_NO_SNAP
 *   16544 end
 *
 * Older formats are read and converted:
 *   3-5 (15584 B): 80-byte controls, no Dest 2 short label.
 *   1-4: no short labels (the grid shows the label's first characters).
 *   1-3: flags 0 (in Random and snapshots), no special knobs, screensaver
 *     10 min, Random 100 % / no glide (format 3's flags bit 0, "in Random",
 *     was never used).
 *   1 (9440 B): 48-byte controls with 14-byte dests (no dflags / custom
 *     display), display 4 = bipolar (now display 127 + E1_DF_BIPOLAR);
 *     LED levels default.
 *   2 (12512 B): 64-byte controls, no label2.
 *   1 and 2: a CC14 pair stored the wrong way round (MSB on n + 32, LSB on
 *     n, as the pre-format-3 .oxie16 import made them) is swapped to the
 *     standard MSB n / LSB n + 32; a bipolar dest whose anchor sits at min
 *     gets the middle (E1_DF_BIPOLAR's default).
 *
 * File (/apps/compagnon/scene00a.bin and scene00b.bin): a 20-byte header,
 * then the blob:
 *   "E1SC", format u16, header size u16 (20), seq u32, blob length u32,
 *   CRC-32 (zlib's) of the blob u32
 *
 * Safe saves: the scene lives in two files. Loading takes the valid one
 * with the higher seq; saving writes the other one (the older or broken
 * one) with seq + 1. A power loss mid-write breaks only the file being
 * written (its CRC fails), never the last good one; a bad file is never
 * loaded. The launcher rewrites files in place, hence the two.
 *
 * Old formats: e1_store_decode() takes the file's format number, so a
 * newer firmware converts an older file instead of refusing it.
 */
#ifndef E1_STORE_H
#define E1_STORE_H
#include <stdint.h>
#include "model.h"

#define E1_FMT_VERSION 6u
#define E1_BLOB_SCENE 0
#define E1_BLOB_PAGES 32
#define E1_BLOB_PAGE_SIZE 16
#define E1_BLOB_CTLS 224
#define E1_BLOB_CTL_SIZE 85
#define E1_BLOB_DEST_SIZE 24
#define E1_BLOB_SIZE (E1_BLOB_CTLS + E1_CONTROLS * E1_BLOB_CTL_SIZE) /* 16544 */
#define E1_BLOB_V5_CTL_SIZE 80
#define E1_BLOB_V5_SIZE (E1_BLOB_CTLS + E1_CONTROLS * E1_BLOB_V5_CTL_SIZE) /* 15584: formats 3-5 */
#define E1_BLOB_V2_CTL_SIZE 64
#define E1_BLOB_V2_SIZE (E1_BLOB_CTLS + E1_CONTROLS * E1_BLOB_V2_CTL_SIZE) /* 12512 */
#define E1_BLOB_V1_CTL_SIZE 48
#define E1_BLOB_V1_SIZE (E1_BLOB_CTLS + E1_CONTROLS * E1_BLOB_V1_CTL_SIZE) /* 9440 */
#define E1_FILE_HDR 20
#define E1_FILE_SIZE (E1_FILE_HDR + E1_BLOB_SIZE)

enum { E1_STORE_OK, E1_STORE_BAD_MAGIC = -1, E1_STORE_BAD_SIZE = -2, E1_STORE_BAD_CRC = -3,
       E1_STORE_BAD_FORMAT = -4 };

uint32_t e1_crc32(const uint8_t *p, uint32_t n);

/* Scene -> blob (E1_BLOB_SIZE bytes). */
void e1_store_encode(const e1_scene_t *s, uint8_t *blob);
/* Bytes off .. off + len - 1 of that blob, with no blob-sized buffer (the
 * editor's READ: the file buffer may be lent to the looper). */
void e1_store_encode_part(const e1_scene_t *s, uint32_t off, uint32_t len, uint8_t *out);
/* Blob of format fmt (1 to 6) -> scene, then sanitized. Returns E1_STORE_OK (or a
 * positive count of clamped fields) or a negative E1_STORE_*; on failure
 * the scene is untouched. */
int e1_store_decode(const uint8_t *blob, uint32_t len, uint32_t fmt, e1_scene_t *s);

/* Writes the file header for blob (at file + E1_FILE_HDR) with seq. */
void e1_file_seal(uint8_t *file, uint32_t seq);
/* Checks a whole file of len bytes: E1_STORE_OK with *seq and *fmt
 * filled, or a negative E1_STORE_*. The blob is at file + E1_FILE_HDR. */
int e1_file_check(const uint8_t *file, uint32_t len, uint32_t *seq, uint32_t *fmt);
/* The same header for other files (magic: 4 chars; len: the payload's
 * bytes after the header): presets "E1PR", snapshots "E1SN". */
void e1_file_seal_as(uint8_t *file, const char *magic, uint16_t fmt, uint32_t seq, uint32_t len);
int e1_file_check_as(const uint8_t *file, uint32_t len, const char *magic, uint32_t *seq, uint32_t *fmt);

/* The safe-save pair: what's known of the two files. */
typedef struct {
    uint8_t valid[2];
    uint32_t seq[2];
} e1_pair_t;

/* The file to load: 0 or 1, or -1 if neither is valid. */
int e1_pair_newest(const e1_pair_t *p);
/* The file to write next (never the newest valid one) and its seq. */
int e1_pair_target(const e1_pair_t *p, uint32_t *seq);
/* Record a successful write. */
void e1_pair_written(e1_pair_t *p, int which, uint32_t seq);

#endif
