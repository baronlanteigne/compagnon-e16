/*
 * Reference data from the C core for test/editor_codec_test.mjs, which holds
 * the web editor's JS codec to it.
 *
 *   blobdump dump <dir>  writes default.blob, uroboros.blob, uroboros.e16scene
 *                        (seq 5), uroboros.v1.blob / .v2.blob (formats 1 / 2),
 *                        uroboros.v2old.blob (format 2, as the old import made
 *                        it: CC14 pairs inverted, bipolar anchors at min), messy.blob +
 *                        messy.fixed.blob (out-of-range fields, and what
 *                        decode makes of them), phase6.blob (uroboros with
 *                        phase 6's fields set), pack7.bin, values.txt
 *                        (e1_value_text cases)
 *   blobdump device      Compagnon's editor end on stdin/stdout: each line in is
 *                        a SysEx message in hex, each line out its reply in
 *                        hex ("-" for none). Starts on the uroboros scene.
 */
#include <stdio.h>
#include <string.h>
#include "model.h"
#include "store.h"
#include "proto.h"
#include "editor.h"
#include "old_formats.h"

extern const e1_scene_t e1_scene_uroboros;

static e1_scene_t scene;
static uint8_t blob[E1_BLOB_SIZE], file[E1_FILE_SIZE], ebuf[E1_FILE_SIZE];

static int put(const char *dir, const char *name, const void *p, size_t n)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(p, 1, n, f) != n) {
        fprintf(stderr, "blobdump: can't write %s\n", path);
        return 1;
    }
    fclose(f);
    return 0;
}

/* values.txt: e1_value_text() over displays, flags and positions, one
 * "display dflags dec lo hi min max unit|pos|text" line each. */
static int values(const char *dir)
{
    static const uint16_t pos[] = {0, 1, 2, 64, 129, 8191, 8192, 8193, 12000, 16254, 16382, 16383};
    static const struct { int16_t lo, hi; uint8_t dec; const char *unit; } cu[] = {
        {0, 100, 0, ""}, {-120, 120, 1, "dB"}, {20, 20000, 0, "Hz"}, {100, 0, 2, ""},
        {-32768, 32767, 3, "kHz"}, {-5, 5, 0, "st"}, {0, 1, 3, "%"}, {500, -500, 1, ""},
    };
    static const struct { uint16_t min, max; } rg[] = {{0, 127}, {127, 0}, {0, 16383}, {16383, 3}, {64, 64}};
    char path[512], txt[E1_VALUE_LEN + 1];
    snprintf(path, sizeof path, "%s/values.txt", dir);
    FILE *f = fopen(path, "w");
    if (!f)
        return 1;
    e1_dest_t d;
    for (int disp = 0; disp < E1_DISP_COUNT; disp++)
        for (int fl = 0; fl < 2; fl++)
            for (int c = 0; c < (disp == E1_DISP_CUSTOM ? 8 : 1); c++)
                for (int r = 0; r < (disp == E1_DISP_RAW || disp == E1_DISP_LIVEDB ? 5 : 1); r++)
                    for (size_t p = 0; p < sizeof pos / sizeof pos[0]; p++) {
                        memset(&d, 0, sizeof d);
                        d.type = E1_T_CC14;
                        d.display = (uint8_t)disp;
                        d.dflags = (uint8_t)fl;
                        d.disp_lo = cu[c].lo;
                        d.disp_hi = cu[c].hi;
                        d.disp_dec = cu[c].dec;
                        memcpy(d.unit, cu[c].unit, strlen(cu[c].unit) < E1_UNIT_LEN ? strlen(cu[c].unit) : E1_UNIT_LEN);
                        d.min = rg[r].min;
                        d.max = rg[r].max;
                        int n = e1_value_text(&d, pos[p], txt);
                        if (n < 0 || n > E1_VALUE_LEN || (int)strlen(txt) != n) {
                            fprintf(stderr, "blobdump: value text length %d\n", n);
                            fclose(f);
                            return 1;
                        }
                        fprintf(f, "%d %d %d %d %d %d %d %.*s|%u|%s\n", disp, fl, d.disp_dec, d.disp_lo, d.disp_hi,
                                d.min, d.max, E1_UNIT_LEN, d.unit, pos[p], txt);
                    }
    fclose(f);
    return 0;
}

/* livedb.txt: e1_livedb() over every CC value ("d type out db10"), then
 * e1_livedb_out() over every tenth of a dB ("o type db10 out"). */
static int livedb(const char *dir)
{
    char path[512];
    snprintf(path, sizeof path, "%s/livedb.txt", dir);
    FILE *f = fopen(path, "w");
    if (!f)
        return 1;
    for (int t = E1_T_CC7; t <= E1_T_CC14; t++) {
        for (int o = 0; o <= e1_type_max((uint8_t)t); o++)
            fprintf(f, "d %d %d %d\n", t, o, e1_livedb((uint8_t)t, (uint16_t)o));
        for (int db = -720; db <= 80; db++)
            fprintf(f, "o %d %d %d\n", t, db, e1_livedb_out((uint8_t)t, db));
    }
    fclose(f);
    return 0;
}

static int dump(const char *dir)
{
    int bad = livedb(dir);
    e1_scene_default(&scene);
    e1_store_encode(&scene, blob);
    bad |= put(dir, "default.blob", blob, sizeof blob);

    scene = e1_scene_uroboros;
    e1_scene_sanitize(&scene);
    e1_store_encode(&scene, blob);
    bad |= put(dir, "uroboros.blob", blob, sizeof blob);
    memcpy(file + E1_FILE_HDR, blob, sizeof blob);
    e1_file_seal(file, 5);
    bad |= put(dir, "uroboros.e16scene", file, sizeof file);
    static uint8_t v1[E1_BLOB_V1_SIZE], v2[E1_BLOB_V2_SIZE];
    encode_v1(&scene, v1);
    bad |= put(dir, "uroboros.v1.blob", v1, sizeof v1);
    encode_v2(&scene, v2);
    bad |= put(dir, "uroboros.v2.blob", v2, sizeof v2);
    /* format 2 as the old import made it: pairs inverted, bipolar anchors at min */
    e1_scene_t old = scene;
    for (int c = 0; c < E1_CONTROLS; c++)
        for (int d = 0; d < E1_DESTS; d++) {
            e1_dest_t *x = &old.ctl[c].dest[d];
            if (x->type == E1_T_CC14 && x->number + 32 == x->number2) {
                uint8_t t = x->number;
                x->number = x->number2;
                x->number2 = t;
            }
            if (x->dflags & E1_DF_BIPOLAR)
                x->anchor = x->min;
        }
    encode_v2(&old, v2);
    bad |= put(dir, "uroboros.v2old.blob", v2, sizeof v2);

    /* phase 6's fields (format 4) */
    static e1_scene_t p6;
    static uint8_t b6[E1_BLOB_SIZE];
    p6 = scene;
    p6.ssaver = 25;
    p6.page[0].rnd_amt = 150;
    p6.page[0].rnd_glide = 12;
    p6.page[11].rnd_amt = 1;
    p6.page[11].rnd_glide = E1_RND_GLIDE_MAX;
    p6.ctl[14].special = E1_SP_SNAP;
    p6.ctl[14].push = E1_PUSH_NONE;
    p6.ctl[15].special = E1_SP_RAND;
    p6.ctl[15].push = E1_PUSH_NONE;
    p6.ctl[2].flags = E1_CF_NO_SNAP;
    p6.ctl[3].flags = E1_CF_NO_RANDOM | E1_CF_NO_SNAP;
    p6.ctl[191].flags = E1_CF_NO_RANDOM;
    memcpy(p6.ctl[0].abbr, "cut", 3);                   /* short labels (format 5) */
    memcpy(p6.ctl[1].abbr, "ABCDE", 5);
    p6.ctl[4].push = E1_PUSH_CC_TOG;                    /* CC pushes (dest 1's reserved bytes) */
    p6.ctl[4].push_cc = 64;
    p6.ctl[4].push_route = E1_ROUTE(10, E1_PORT_TRS1 | E1_PORT_USB);
    p6.ctl[5].push = E1_PUSH_CC_MOM;
    p6.ctl[5].push_cc = 127;
    p6.ctl[5].push_route = E1_ROUTE(16, 0);
    p6.page[2].anc_ramp = 7;                            /* anchor ramps (Dec 13) */
    p6.page[11].anc_ramp = E1_RAMP_MAX;
    p6.ctl[6].push = E1_PUSH_ANCHOR;
    p6.ctl[6].dest[0].ramp = 1;                         /* its own: 0 s */
    p6.ctl[7].push = E1_PUSH_ANCHOR;
    p6.ctl[7].dest[0].ramp = E1_RAMP_MAX + 1;           /* 5 s */
    p6.ctl[9].push = E1_PUSH_SWAP;                      /* Dest 2 short labels (format 6) */
    memcpy(p6.ctl[9].label2, "second", 6);
    memcpy(p6.ctl[9].abbr2, "Sec", 3);
    memcpy(p6.ctl[10].abbr2, "VWXYZ", 5);
    if (e1_scene_sanitize(&p6)) {
        fprintf(stderr, "blobdump: phase 6 scene not clean\n");
        bad = 1;
    }
    e1_store_encode(&p6, b6);
    bad |= put(dir, "phase6.blob", b6, sizeof b6);

    /* out-of-range everything */
    uint8_t *k = blob + E1_BLOB_CTLS;
    blob[1] = 0x01;                                     /* title: control char */
    blob[10] = E1_ACC_SCENE;                            /* scene accel can't be SCENE */
    blob[15] = 17;                                      /* PC channel */
    blob[16] = 8;                                       /* broadcast ports */
    blob[17] = 101;                                     /* LED level */
    blob[18] = 200;                                     /* background level */
    blob[E1_BLOB_PAGES + 2 * E1_BLOB_PAGE_SIZE + 10] = 40;  /* page 3 channel */
    blob[E1_BLOB_PAGES + 3 * E1_BLOB_PAGE_SIZE + 11] = 9;   /* page 4 ports */
    blob[E1_BLOB_PAGES + 4 * E1_BLOB_PAGE_SIZE + 3] = 0;    /* page 5 title cut... */
    blob[E1_BLOB_PAGES + 4 * E1_BLOB_PAGE_SIZE + 5] = 'x';  /* ...with junk after */
    k[0] = 9;                                           /* ctl 0: type -> Off, range clamps */
    memcpy(k + 3 * E1_BLOB_CTL_SIZE + 48, "a\x80" "b\0zz\0\0\0\0", 10); /* ctl 3 label */
    memcpy(k + 4 * E1_BLOB_CTL_SIZE + 18, "\x01" "k", 2);   /* ctl 4 unit: a control char */
    k[4 * E1_BLOB_CTL_SIZE + 13] = 7;                   /* ctl 4 decimals */
    k[4 * E1_BLOB_CTL_SIZE + E1_BLOB_DEST_SIZE + 12] = 6; /* ctl 4 dest 2 flags */
    k[5 * E1_BLOB_CTL_SIZE + 8] = 0xFF;                 /* ctl 5 dest 1 max 0xFFxx */
    k[5 * E1_BLOB_CTL_SIZE + 9] = 0xFF;
    k[6 * E1_BLOB_CTL_SIZE + E1_BLOB_DEST_SIZE + 5] = 9; /* ctl 6 dest 2 display */
    k[7 * E1_BLOB_CTL_SIZE + 61] = E1_PUSH_COUNT;       /* ctl 7 push */
    k[8 * E1_BLOB_CTL_SIZE + 62] = E1_ACC_COUNT;        /* ctl 8 accel */
    k[9 * E1_BLOB_CTL_SIZE + 1] = 99;                   /* ctl 9 channel */
    k[10 * E1_BLOB_CTL_SIZE + 3] = 200;                 /* ctl 10 CC number */
    k[11 * E1_BLOB_CTL_SIZE + 64] = 'x';                /* ctl 11 label2: "x", NUL, junk */
    k[11 * E1_BLOB_CTL_SIZE + 66] = 'y';
    k[12 * E1_BLOB_CTL_SIZE + 65] = 0x7F;               /* ctl 12 label2 DEL */
    blob[14] = 1;                                       /* reserved (was the CC14 byte order) */
    blob[27] = E1_SSAVER_MAX + 1;                       /* screensaver minutes */
    blob[E1_BLOB_PAGES + 5 * E1_BLOB_PAGE_SIZE + 12] = E1_RND_AMT_MAX + 1; /* page 6 Random amount */
    blob[E1_BLOB_PAGES + 6 * E1_BLOB_PAGE_SIZE + 13] = E1_RND_GLIDE_MAX + 1; /* page 7 glide */
    blob[E1_BLOB_PAGES + 7 * E1_BLOB_PAGE_SIZE + 12] = 0; /* page 8 amount 0: reads as 100, no fix */
    k[13 * E1_BLOB_CTL_SIZE + 63] = 4;                  /* ctl 13 flags */
    k[14 * E1_BLOB_CTL_SIZE + 74] = E1_SP_COUNT;        /* ctl 14 special */
    k[15 * E1_BLOB_CTL_SIZE + 74] = E1_SP_RAND;         /* ctl 15: special + Swap -> push none */
    k[15 * E1_BLOB_CTL_SIZE + 61] = E1_PUSH_SWAP;
    k[16 * E1_BLOB_CTL_SIZE + 75] = 'a';                /* ctl 16 short label: "a", NUL, junk */
    k[16 * E1_BLOB_CTL_SIZE + 77] = 'z';
    k[17 * E1_BLOB_CTL_SIZE + 76] = 0x01;               /* ctl 17 short label: a control char */
    k[18 * E1_BLOB_CTL_SIZE + 21] = 200;                /* ctl 18 CC push: CC, channel, ports */
    k[18 * E1_BLOB_CTL_SIZE + 22] = 40;
    k[18 * E1_BLOB_CTL_SIZE + 23] = 9;
    k[19 * E1_BLOB_CTL_SIZE + 74] = E1_SP_SNAP;         /* ctl 19: special + CC push -> push none */
    k[19 * E1_BLOB_CTL_SIZE + 61] = E1_PUSH_CC_MOM;
    bad |= put(dir, "messy.blob", blob, sizeof blob);
    if (e1_store_decode(blob, sizeof blob, E1_FMT_VERSION, &scene) <= 0) {
        fprintf(stderr, "blobdump: messy blob decoded clean?\n");
        bad = 1;
    }
    e1_store_encode(&scene, blob);
    bad |= put(dir, "messy.fixed.blob", blob, sizeof blob);

    bad |= values(dir);

    uint8_t raw[256], enc[300];
    for (int i = 0; i < 256; i++)
        raw[i] = (uint8_t)i;
    int n = e1_pack7(raw, 256, enc, sizeof enc);
    bad |= put(dir, "pack7.bin", enc, (size_t)n);
    return bad;
}

static int nib(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static int device(void)
{
    static char line[2048];
    static uint8_t msg[1024], reply[E1_PROTO_MAX];
    static e1_cmd_t cmd;
    static e1_editor_t ed;
    scene = e1_scene_uroboros;
    e1_scene_sanitize(&scene);
    e1_editor_init(&ed, &scene, ebuf);
    while (fgets(line, sizeof line, stdin)) {
        int n = 0;
        for (char *p = line; p[0] && p[1] && n < (int)sizeof msg;) {
            int a = nib(p[0]), b = nib(p[1]);
            if (a >= 0 && b >= 0) {
                msg[n++] = (uint8_t)(a << 4 | b);
                p += 2;
            } else {
                p++;
            }
        }
        int r = e1_proto_parse(msg, n, &cmd), k = 0;
        if (r < 0) {
            k = e1_proto_ack(reply, cmd.cmd, (uint8_t)-r);
        } else if (r > 0) {
            if (cmd.cmd >= E1_CMD_HELLO && cmd.cmd <= E1_CMD_COMMIT) {
                k = e1_editor_handle(&ed, &cmd, reply, sizeof reply);
                if (k == 0 && ed.committed) { /* app.c: remap, save, then ACK */
                    ed.committed = 0;
                    k = e1_proto_ack(reply, E1_CMD_COMMIT, E1_OK);
                }
            } else {
                k = e1_proto_ack(reply, cmd.cmd, E1_ERR_NOT_YET);
            }
        }
        if (k <= 0) {
            puts("-");
        } else {
            for (int i = 0; i < k; i++)
                printf("%02x", reply[i]);
            putchar('\n');
        }
        fflush(stdout);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "dump") == 0)
        return dump(argv[2]);
    if (argc == 2 && strcmp(argv[1], "device") == 0)
        return device();
    fprintf(stderr, "usage: blobdump dump <dir> | blobdump device\n");
    return 2;
}
