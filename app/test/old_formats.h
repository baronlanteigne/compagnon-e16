/*
 * Test helpers: the scene blob as older firmware wrote it (store.h), for
 * the conversion tests (core_test.c) and the editor's (blobdump.c).
 */
#ifndef E1_OLD_FORMATS_H
#define E1_OLD_FORMATS_H
#include <string.h>
#include "model.h"
#include "store.h"

static void old_put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void old_scene_pages(const e1_scene_t *s, uint8_t *b, int levels)
{
    memcpy(b, s->title, 10);
    b[10] = s->accel;
    b[11] = s->tx_entry;
    b[12] = s->tx_page;
    b[13] = s->tx_preset;
    b[15] = s->pc_channel;
    b[16] = s->bcast_ports;
    if (levels) {
        b[17] = s->led_level;
        b[18] = s->bg_level;
    }
    for (int p = 0; p < E1_PAGES; p++) {
        memcpy(b + 32 + p * 16, s->page[p].title, 10);
        b[32 + p * 16 + 10] = s->page[p].channel;
        b[32 + p * 16 + 11] = s->page[p].ports;
    }
}

/* Format 1 (before 2026-12-08): 48-byte controls, 14-byte dests, display 4 = bipolar. */
static void encode_v1(const e1_scene_t *s, uint8_t *b)
{
    memset(b, 0, E1_BLOB_V1_SIZE);
    old_scene_pages(s, b, 0);
    for (int c = 0; c < E1_CONTROLS; c++) {
        const e1_control_t *k = &s->ctl[c];
        uint8_t *q = b + E1_BLOB_CTLS + c * E1_BLOB_V1_CTL_SIZE;
        for (int d = 0; d < 2; d++) {
            const e1_dest_t *x = &k->dest[d];
            uint8_t *r = q + d * 14;
            r[0] = x->type;
            r[1] = x->channel;
            r[2] = x->ports;
            r[3] = x->number;
            r[4] = x->number2;
            r[5] = (x->dflags & E1_DF_BIPOLAR) ? 4 : x->display;
            old_put16(r + 6, x->min);
            old_put16(r + 8, x->max);
            old_put16(r + 10, x->anchor);
        }
        memcpy(q + 28, k->label, 10);
        memcpy(q + 38, k->rgb, 3);
        q[41] = k->push;
        q[42] = k->accel;
        q[43] = k->flags;
    }
}

/* Format 2 (2026-12-07): 64-byte controls, no label2. */
static void encode_v2(const e1_scene_t *s, uint8_t *b)
{
    memset(b, 0, E1_BLOB_V2_SIZE);
    old_scene_pages(s, b, 1);
    for (int c = 0; c < E1_CONTROLS; c++) {
        const e1_control_t *k = &s->ctl[c];
        uint8_t *q = b + E1_BLOB_CTLS + c * E1_BLOB_V2_CTL_SIZE;
        for (int d = 0; d < 2; d++) {
            const e1_dest_t *x = &k->dest[d];
            uint8_t *r = q + d * E1_BLOB_DEST_SIZE;
            r[0] = x->type;
            r[1] = x->channel;
            r[2] = x->ports;
            r[3] = x->number;
            r[4] = x->number2;
            r[5] = x->display;
            old_put16(r + 6, x->min);
            old_put16(r + 8, x->max);
            old_put16(r + 10, x->anchor);
            r[12] = x->dflags;
            r[13] = x->disp_dec;
            old_put16(r + 14, (uint16_t)x->disp_lo);
            old_put16(r + 16, (uint16_t)x->disp_hi);
            memcpy(r + 18, x->unit, E1_UNIT_LEN);
        }
        memcpy(q + 48, k->label, 10);
        memcpy(q + 58, k->rgb, 3);
        q[61] = k->push;
        q[62] = k->accel;
        q[63] = k->flags;
    }
}

#endif
