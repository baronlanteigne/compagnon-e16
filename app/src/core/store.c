/* Compagnon core: scene files (store.h has the formats). */
#include "store.h"

uint32_t e1_crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_bytes(uint8_t *dst, const void *src, int n)
{
    const uint8_t *s = src;
    for (int i = 0; i < n; i++)
        dst[i] = s[i];
}

static void get_bytes(void *dst, const uint8_t *src, int n)
{
    uint8_t *d = dst;
    for (int i = 0; i < n; i++)
        d[i] = src[i];
}

static void encode_dest(const e1_dest_t *d, uint8_t *p)
{
    p[0] = d->type;
    p[1] = d->channel;
    p[2] = d->ports;
    p[3] = d->number;
    p[4] = d->number2;
    p[5] = d->display;
    put16(p + 6, d->min);
    put16(p + 8, d->max);
    put16(p + 10, d->anchor);
    p[12] = d->dflags;
    p[13] = d->disp_dec;
    put16(p + 14, (uint16_t)d->disp_lo);
    put16(p + 16, (uint16_t)d->disp_hi);
    put_bytes(p + 18, d->unit, E1_UNIT_LEN);
}

/* The 12 bytes format 1 and 2 share. */
static void decode_dest_common(e1_dest_t *d, const uint8_t *p)
{
    d->type = p[0];
    d->channel = p[1];
    d->ports = p[2];
    d->number = p[3];
    d->number2 = p[4];
    d->display = p[5];
    d->min = get16(p + 6);
    d->max = get16(p + 8);
    d->anchor = get16(p + 10);
}

static void decode_dest(e1_dest_t *d, const uint8_t *p)
{
    decode_dest_common(d, p);
    d->dflags = p[12];
    d->disp_dec = p[13];
    d->disp_lo = (int16_t)get16(p + 14);
    d->disp_hi = (int16_t)get16(p + 16);
    get_bytes(d->unit, p + 18, E1_UNIT_LEN);
}

static void decode_dest_v1(e1_dest_t *d, const uint8_t *p)
{
    decode_dest_common(d, p);
    if (d->display == 4) { /* format 1's "bipolar" display */
        d->display = E1_DISP_127;
        d->dflags = E1_DF_BIPOLAR;
    }
}

/* The scene and page records: blob bytes 0 .. E1_BLOB_CTLS - 1. */
static void encode_head(const e1_scene_t *s, uint8_t *blob)
{
    for (int i = 0; i < E1_BLOB_CTLS; i++)
        blob[i] = 0;
    uint8_t *p = blob + E1_BLOB_SCENE;
    put_bytes(p, s->title, E1_LABEL_LEN);
    p[10] = s->accel;
    p[11] = s->tx_entry;
    p[12] = s->tx_page;
    p[13] = s->tx_preset;
    p[15] = s->pc_channel;
    p[16] = s->bcast_ports;
    p[17] = s->led_level;
    p[18] = s->bg_level;
    p[19] = s->loop_mode;
    p[20] = s->loop_quant;
    p[21] = s->loop_len;
    p[22] = s->loop_odub;
    p[23] = s->loop_stime;
    p[24] = s->loop_smode;
    put16(p + 25, s->bpm_x10);
    p[27] = s->ssaver;
    p[28] = s->state_ask;
    for (int pg = 0; pg < E1_PAGES; pg++) {
        p = blob + E1_BLOB_PAGES + pg * E1_BLOB_PAGE_SIZE;
        put_bytes(p, s->page[pg].title, E1_LABEL_LEN);
        p[10] = s->page[pg].channel;
        p[11] = s->page[pg].ports;
        p[12] = s->page[pg].rnd_amt;
        p[13] = s->page[pg].rnd_glide;
        p[14] = s->page[pg].anc_ramp;
    }
}

/* One control's record: E1_BLOB_CTL_SIZE bytes. */
static void encode_ctl(const e1_control_t *k, uint8_t *p)
{
    for (int i = 0; i < E1_BLOB_CTL_SIZE; i++)
        p[i] = 0;
    encode_dest(&k->dest[0], p);
    encode_dest(&k->dest[1], p + E1_BLOB_DEST_SIZE);
    p[21] = k->push_cc; /* dest 1's reserved bytes */
    p[22] = E1_ROUTE_CH(k->push_route);
    p[23] = E1_ROUTE_PORTS(k->push_route);
    p[45] = k->dest[0].ramp; /* dest 2's reserved bytes (Dec 13) */
    put_bytes(p + 48, k->label, E1_LABEL_LEN);
    put_bytes(p + 58, k->rgb, 3);
    p[61] = k->push;
    p[62] = k->accel;
    p[63] = k->flags;
    put_bytes(p + 64, k->label2, E1_LABEL_LEN);
    p[74] = k->special;
    put_bytes(p + 75, k->abbr, E1_ABBR_LEN);
    put_bytes(p + 80, k->abbr2, E1_ABBR_LEN);
}

void e1_store_encode(const e1_scene_t *s, uint8_t *blob)
{
    encode_head(s, blob);
    for (int c = 0; c < E1_CONTROLS; c++)
        encode_ctl(&s->ctl[c], blob + E1_BLOB_CTLS + c * E1_BLOB_CTL_SIZE);
}

void e1_store_encode_part(const e1_scene_t *s, uint32_t off, uint32_t len, uint8_t *out)
{
    uint8_t rec[E1_BLOB_CTLS]; /* the head, or one control (smaller) */
    if (off > E1_BLOB_SIZE || len > E1_BLOB_SIZE - off)
        return;
    while (len) {
        uint32_t base = 0, size = E1_BLOB_CTLS;
        if (off < E1_BLOB_CTLS) {
            encode_head(s, rec);
        } else {
            uint32_t c = (off - E1_BLOB_CTLS) / E1_BLOB_CTL_SIZE;
            base = E1_BLOB_CTLS + c * E1_BLOB_CTL_SIZE;
            size = E1_BLOB_CTL_SIZE;
            encode_ctl(&s->ctl[c], rec);
        }
        uint32_t n = base + size - off;
        if (n > len)
            n = len;
        for (uint32_t i = 0; i < n; i++)
            out[i] = rec[off - base + i];
        out += n;
        off += n;
        len -= n;
    }
}

/* Formats 1-2 -> 3 (store.h): standard CC14 pairs, bipolar anchors. */
static void convert_dest(e1_dest_t *d)
{
    if (d->type == E1_T_CC14 && d->number2 + 32u == d->number) {
        uint8_t t = d->number;
        d->number = d->number2;
        d->number2 = t;
    }
    if ((d->dflags & E1_DF_BIPOLAR) && d->anchor == d->min)
        d->anchor = (uint16_t)(((uint32_t)d->min + d->max + 1u) / 2u);
}

int e1_store_decode(const uint8_t *blob, uint32_t len, uint32_t fmt, e1_scene_t *s)
{
    static const uint32_t sizes[6] = {E1_BLOB_V1_SIZE, E1_BLOB_V2_SIZE, E1_BLOB_V5_SIZE, E1_BLOB_V5_SIZE,
                                      E1_BLOB_V5_SIZE, E1_BLOB_SIZE};
    static const uint32_t strides[6] = {E1_BLOB_V1_CTL_SIZE, E1_BLOB_V2_CTL_SIZE, E1_BLOB_V5_CTL_SIZE,
                                        E1_BLOB_V5_CTL_SIZE, E1_BLOB_V5_CTL_SIZE, E1_BLOB_CTL_SIZE};
    if (fmt < 1u || fmt > 6u)
        return E1_STORE_BAD_FORMAT; /* format 7 and up: convert here */
    int v4 = fmt >= 4u;
    int v1 = fmt == 1u;
    if (len != sizes[fmt - 1])
        return E1_STORE_BAD_SIZE;
    uint8_t *z = (uint8_t *)s;
    for (unsigned i = 0; i < sizeof *s; i++)
        z[i] = 0;
    const uint8_t *p = blob + E1_BLOB_SCENE;
    get_bytes(s->title, p, E1_LABEL_LEN);
    s->accel = p[10];
    s->tx_entry = p[11];
    s->tx_page = p[12];
    s->tx_preset = p[13];
    s->pc_channel = p[15];
    s->bcast_ports = p[16];
    s->led_level = v1 ? E1_LED_DEFAULT : p[17];
    s->bg_level = v1 ? E1_BG_DEFAULT : p[18];
    /* the looper's bytes: 0 in files from before phase 3 (and formats 1-2) */
    s->loop_mode = p[19];
    s->loop_quant = p[20];
    s->loop_len = p[21] ? p[21] : E1_LOOP_LEN_DEFAULT;
    s->loop_odub = p[22];
    s->loop_stime = p[23];
    s->loop_smode = p[24];
    s->bpm_x10 = get16(p + 25);
    if (!s->bpm_x10)
        s->bpm_x10 = E1_BPM_DEFAULT;
    s->ssaver = v4 ? p[27] : (uint8_t)E1_SSAVER_DEFAULT;
    s->state_ask = v4 ? p[28] : 0; /* a reserved 0 before Dec 10 */
    for (int pg = 0; pg < E1_PAGES; pg++) {
        p = blob + E1_BLOB_PAGES + pg * E1_BLOB_PAGE_SIZE;
        get_bytes(s->page[pg].title, p, E1_LABEL_LEN);
        s->page[pg].channel = p[10];
        s->page[pg].ports = p[11];
        s->page[pg].rnd_amt = v4 && p[12] ? p[12] : (uint8_t)E1_RND_AMT_DEFAULT;
        s->page[pg].rnd_glide = v4 ? p[13] : 0;
        s->page[pg].anc_ramp = v4 ? p[14] : 0; /* a reserved 0 before Dec 13 */
    }
    int fixed = 0; /* the CC push's route, out of range: fixed here (it's packed) */
    for (int c = 0; c < E1_CONTROLS; c++) {
        e1_control_t *k = &s->ctl[c];
        p = blob + E1_BLOB_CTLS + c * strides[fmt - 1];
        if (!v1) { /* dest 1's reserved bytes, 0 before Dec 11 */
            uint8_t ch = p[22], pt = p[23];
            fixed += (ch > 16) + (pt > E1_PORT_ALL);
            k->push_cc = p[21];
            k->push_route = E1_ROUTE(ch > 16 ? 0 : ch, pt > E1_PORT_ALL ? 0 : pt);
        }
        uint8_t ramp = v1 ? 0 : p[45]; /* dest 2's reserved, 0 before Dec 13 */
        if (v1) {
            decode_dest_v1(&k->dest[0], p);
            decode_dest_v1(&k->dest[1], p + 14);
            p += 28 - 48; /* label etc. sit 20 bytes earlier than in format 2+ */
        } else {
            decode_dest(&k->dest[0], p);
            decode_dest(&k->dest[1], p + E1_BLOB_DEST_SIZE);
        }
        k->dest[0].ramp = ramp;
        get_bytes(k->label, p + 48, E1_LABEL_LEN);
        get_bytes(k->rgb, p + 58, 3);
        k->push = p[61];
        k->accel = p[62];
        k->flags = v4 ? p[63] : 0; /* format 3's "in Random" bit was never used: all in */
        k->special = v4 ? p[74] : (uint8_t)E1_SP_NONE;
        if (fmt >= 5u)
            get_bytes(k->abbr, p + 75, E1_ABBR_LEN);
        if (fmt >= 6u)
            get_bytes(k->abbr2, p + 80, E1_ABBR_LEN);
        if (fmt >= 3u)
            get_bytes(k->label2, p + 64, E1_LABEL_LEN);
        else
            for (int d = 0; d < E1_DESTS; d++)
                convert_dest(&k->dest[d]);
    }
    return e1_scene_sanitize(s) + fixed;
}

void e1_file_seal_as(uint8_t *file, const char *magic, uint16_t fmt, uint32_t seq, uint32_t len)
{
    for (int i = 0; i < 4; i++)
        file[i] = (uint8_t)magic[i];
    put16(file + 4, fmt);
    put16(file + 6, E1_FILE_HDR);
    put32(file + 8, seq);
    put32(file + 12, len);
    put32(file + 16, e1_crc32(file + E1_FILE_HDR, len));
}

void e1_file_seal(uint8_t *file, uint32_t seq)
{
    e1_file_seal_as(file, "E1SC", (uint16_t)E1_FMT_VERSION, seq, E1_BLOB_SIZE);
}

int e1_file_check(const uint8_t *file, uint32_t len, uint32_t *seq, uint32_t *fmt)
{
    return e1_file_check_as(file, len, "E1SC", seq, fmt);
}

int e1_file_check_as(const uint8_t *file, uint32_t len, const char *magic, uint32_t *seq, uint32_t *fmt)
{
    if (len < E1_FILE_HDR)
        return E1_STORE_BAD_SIZE;
    for (int i = 0; i < 4; i++)
        if (file[i] != (uint8_t)magic[i])
            return E1_STORE_BAD_MAGIC;
    uint32_t hdr = get16(file + 6), blen = get32(file + 12);
    if (hdr < E1_FILE_HDR || hdr > len || blen != len - hdr)
        return E1_STORE_BAD_SIZE;
    if (e1_crc32(file + hdr, blen) != get32(file + 16))
        return E1_STORE_BAD_CRC;
    *fmt = get16(file + 4);
    *seq = get32(file + 8);
    return E1_STORE_OK;
}

int e1_pair_newest(const e1_pair_t *p)
{
    if (p->valid[0] && p->valid[1])
        return (int32_t)(p->seq[1] - p->seq[0]) > 0 ? 1 : 0; /* wrap-safe */
    if (p->valid[0])
        return 0;
    if (p->valid[1])
        return 1;
    return -1;
}

int e1_pair_target(const e1_pair_t *p, uint32_t *seq)
{
    int n = e1_pair_newest(p);
    *seq = n < 0 ? 1u : p->seq[n] + 1u;
    return n == 0 ? 1 : 0;
}

void e1_pair_written(e1_pair_t *p, int which, uint32_t seq)
{
    p->valid[which] = 1;
    p->seq[which] = seq;
}
