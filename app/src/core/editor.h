/*
 * Compagnon core: the editor side of the SysEx protocol (proto.h, commands
 * 40-43): HELLO, READ and WRITE of the scene blob, staged COMMIT.
 *
 * One buffer of E1_FILE_SIZE bytes (header + blob) serves WRITE, the
 * file load and the save. READ encodes each chunk as it's asked for and
 * never touches it, so the app can lend the buffer to the looper whenever
 * no WRITE is staged and no save is running. The blob part holds either
 *   STALE    nothing useful
 *   CURRENT  the scene as encoded for a save
 *   STAGING  what WRITE has put there since the last READ or COMMIT
 * A READ while STAGING drops the staged copy (the editor reads, then
 * writes, then commits; never interleaved).
 *
 * The app, for each of our SysEx with cmd 40-43:
 *   a WRITE while not STAGING: make the buffer the editor's first
 *   n = e1_editor_handle(ed, &cmd, out, cap)
 *   n > 0: send out (a reply or an ACK)
 *   n == 0 and ed->committed: the scene was replaced; remap, save, then
 *          send ACK(43, the save's err)
 */
#ifndef E1_EDITOR_H
#define E1_EDITOR_H
#include <stdint.h>
#include "model.h"
#include "proto.h"
#include "store.h"

enum { E1_BUF_STALE, E1_BUF_CURRENT, E1_BUF_STAGING };
#define E1_CHUNKS ((E1_BLOB_SIZE + E1_PROTO_CHUNK - 1) / E1_PROTO_CHUNK)

typedef struct {
    e1_scene_t *scene;
    uint8_t *buf;                     /* E1_FILE_SIZE bytes; the blob at + E1_FILE_HDR */
    uint8_t state;                    /* E1_BUF_* */
    uint8_t staged[(E1_CHUNKS + 7) / 8];
    uint8_t committed;                /* set by a COMMIT that replaced the scene */
    uint8_t unsaved;                  /* reported by HELLO (the app keeps it) */
    uint8_t scene_index;
} e1_editor_t;

void e1_editor_init(e1_editor_t *ed, e1_scene_t *scene, uint8_t *buf);
/* The scene changed outside the editor (a label from TouchDesigner). */
void e1_editor_scene_changed(e1_editor_t *ed);
/* Encodes the scene into the buffer (for a save): the buffer is CURRENT. */
void e1_editor_encode(e1_editor_t *ed);
/* Drops a staged copy (a Send that stopped half way): the buffer is free. */
void e1_editor_drop(e1_editor_t *ed);

/* A well-formed command 40-43 (e1_proto_parse); returns the reply's
 * length in out (cap >= E1_PROTO_MAX), or 0 after a successful COMMIT
 * (ed->committed set; the app answers once it has saved). */
int e1_editor_handle(e1_editor_t *ed, const e1_cmd_t *cmd, uint8_t *out, int cap);

#endif
