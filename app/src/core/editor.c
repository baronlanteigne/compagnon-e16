/* Compagnon core: the editor protocol (editor.h has the contract). */
#include "editor.h"

void e1_editor_init(e1_editor_t *ed, e1_scene_t *scene, uint8_t *buf)
{
    uint8_t *b = (uint8_t *)ed;
    for (unsigned i = 0; i < sizeof *ed; i++)
        b[i] = 0;
    ed->scene = scene;
    ed->buf = buf;
    ed->state = E1_BUF_STALE;
}

void e1_editor_scene_changed(e1_editor_t *ed)
{
    if (ed->state == E1_BUF_CURRENT)
        ed->state = E1_BUF_STALE;
}

void e1_editor_drop(e1_editor_t *ed)
{
    if (ed->state == E1_BUF_STAGING)
        ed->state = E1_BUF_STALE;
}

void e1_editor_encode(e1_editor_t *ed)
{
    e1_store_encode(ed->scene, ed->buf + E1_FILE_HDR);
    ed->state = E1_BUF_CURRENT;
}

static int ack(uint8_t *out, uint8_t cmd, uint8_t err)
{
    return e1_proto_ack(out, cmd, err);
}

static int hello(e1_editor_t *ed, uint8_t *out, int cap)
{
    static const char name[] = "compagnon";
    uint8_t r[10 + sizeof name - 1]; /* name from 10 to the end, no NUL */
    r[0] = E1_PROTO_VER;
    r[1] = (uint8_t)E1_FMT_VERSION;
    r[2] = (uint8_t)(E1_FMT_VERSION >> 8);
    r[3] = (uint8_t)E1_BLOB_SIZE;
    r[4] = (uint8_t)(E1_BLOB_SIZE >> 8);
    r[5] = E1_PAGES;
    r[6] = E1_ENCODERS;
    r[7] = E1_LABEL_LEN;
    r[8] = ed->scene_index;
    r[9] = ed->unsaved ? 1 : 0;
    for (int i = 0; i < (int)sizeof name - 1; i++)
        r[10 + i] = (uint8_t)name[i];
    return e1_proto_packed(out, cap, E1_CMD_HELLO, r, (int)sizeof r);
}

static int read_blob(e1_editor_t *ed, const uint8_t *raw, int n, uint8_t *out, int cap)
{
    if (n != 3)
        return ack(out, E1_CMD_READ, E1_ERR_BAD_MSG);
    uint32_t off = (uint32_t)(raw[0] | (raw[1] << 8)), len = raw[2];
    if (len < 1 || len > E1_PROTO_CHUNK || off + len > E1_BLOB_SIZE)
        return ack(out, E1_CMD_READ, E1_ERR_BAD_ARG);
    if (ed->state == E1_BUF_STAGING)
        ed->state = E1_BUF_STALE; /* a READ drops a staged copy */
    uint8_t r[2 + E1_PROTO_CHUNK];
    r[0] = raw[0];
    r[1] = raw[1];
    e1_store_encode_part(ed->scene, off, len, r + 2); /* the buffer isn't touched */
    return e1_proto_packed(out, cap, E1_CMD_READ, r, 2 + (int)len);
}

static int write_blob(e1_editor_t *ed, const uint8_t *raw, int n, uint8_t *out)
{
    if (n < 3)
        return ack(out, E1_CMD_WRITE, E1_ERR_BAD_MSG);
    uint32_t off = (uint32_t)(raw[0] | (raw[1] << 8)), len = (uint32_t)n - 2;
    uint32_t want = E1_BLOB_SIZE - off < E1_PROTO_CHUNK ? E1_BLOB_SIZE - off : E1_PROTO_CHUNK;
    if (off % E1_PROTO_CHUNK || off >= E1_BLOB_SIZE || len != want)
        return ack(out, E1_CMD_WRITE, E1_ERR_BAD_ARG);
    if (ed->state != E1_BUF_STAGING) {
        for (unsigned i = 0; i < sizeof ed->staged; i++)
            ed->staged[i] = 0;
        ed->state = E1_BUF_STAGING;
    }
    uint8_t *blob = ed->buf + E1_FILE_HDR;
    for (uint32_t i = 0; i < len; i++)
        blob[off + i] = raw[2 + i];
    uint32_t c = off / E1_PROTO_CHUNK;
    ed->staged[c >> 3] |= (uint8_t)(1u << (c & 7));
    return ack(out, E1_CMD_WRITE, E1_OK);
}

static int commit(e1_editor_t *ed, uint8_t *out)
{
    if (ed->state != E1_BUF_STAGING)
        return ack(out, E1_CMD_COMMIT, E1_ERR_NOT_STAGED);
    for (int c = 0; c < E1_CHUNKS; c++)
        if (!(ed->staged[c >> 3] >> (c & 7) & 1u))
            return ack(out, E1_CMD_COMMIT, E1_ERR_NOT_STAGED);
    int r = e1_store_decode(ed->buf + E1_FILE_HDR, E1_BLOB_SIZE, E1_FMT_VERSION, ed->scene);
    ed->state = E1_BUF_STALE;
    if (r < 0)
        return ack(out, E1_CMD_COMMIT, E1_ERR_BAD_BLOB);
    ed->committed = 1;
    return 0;
}

int e1_editor_handle(e1_editor_t *ed, const e1_cmd_t *cmd, uint8_t *out, int cap)
{
    uint8_t raw[E1_PROTO_CHUNK + 8];
    int n = 0;
    if (cmd->n) {
        n = e1_unpack7(cmd->data, cmd->n, raw, (int)sizeof raw);
        if (n < 0)
            return ack(out, cmd->cmd, E1_ERR_BAD_MSG);
    }
    switch (cmd->cmd) {
    case E1_CMD_HELLO:
        return hello(ed, out, cap);
    case E1_CMD_READ:
        return read_blob(ed, raw, n, out, cap);
    case E1_CMD_WRITE:
        return write_blob(ed, raw, n, out);
    case E1_CMD_COMMIT:
        return commit(ed, out);
    default:
        return ack(out, cmd->cmd, E1_ERR_BAD_CMD);
    }
}
