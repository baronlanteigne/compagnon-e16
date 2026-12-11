/* Compagnon core: the SysEx protocol (proto.h has the contract). */
#include "proto.h"

#define HDR 5 /* F0 7D 45 31 cmd */

/* Data length rules: exact n, or a range for LABEL and PRESET_NAME. */
static int check(const e1_cmd_t *c)
{
    const uint8_t *d = c->data;
    switch (c->cmd) {
    case E1_CMD_PRESET_LOAD: /* slot, then optionally the target: 0 values, 1 snapshot A, 2 B */
        if (c->n != 1 && c->n != 2)
            return E1_ERR_BAD_MSG;
        return d[0] < 16 && (c->n == 1 || d[1] <= 2) ? E1_OK : E1_ERR_BAD_ARG;
    case E1_CMD_PRESET_STORE:
        return c->n == 1 && d[0] < 16 ? E1_OK : c->n == 1 ? E1_ERR_BAD_ARG : E1_ERR_BAD_MSG;
    case E1_CMD_SNAP_STORE:
        return c->n == 1 && d[0] < 2 ? E1_OK : c->n == 1 ? E1_ERR_BAD_ARG : E1_ERR_BAD_MSG;
    case E1_CMD_RANDOM:
        return c->n == 0 ? E1_OK : E1_ERR_BAD_MSG;
    case E1_CMD_RAND_AMOUNT: {
        if (c->n != 2)
            return E1_ERR_BAD_MSG;
        int a = d[0] | d[1] << 7;
        return a >= 1 && a <= 200 ? E1_OK : E1_ERR_BAD_ARG;
    }
    case E1_CMD_MORPH:
        return c->n == 1 ? E1_OK : E1_ERR_BAD_MSG;
    case E1_CMD_CAPTURE:
    case E1_CMD_PLAY:
        return c->n == 1 && d[0] <= 2 ? E1_OK : c->n == 1 ? E1_ERR_BAD_ARG : E1_ERR_BAD_MSG;
    case E1_CMD_CLEAR:
        return c->n == 1 && (d[0] < 16 || d[0] == 0x7F) ? E1_OK : c->n == 1 ? E1_ERR_BAD_ARG : E1_ERR_BAD_MSG;
    case E1_CMD_SCENE:
        return c->n == 1 && d[0] < 16 ? E1_OK : c->n == 1 ? E1_ERR_BAD_ARG : E1_ERR_BAD_MSG;
    case E1_CMD_PAGE:
        return c->n == 1 && d[0] < 12 ? E1_OK : c->n == 1 ? E1_ERR_BAD_ARG : E1_ERR_BAD_MSG;
    case E1_CMD_LABEL:
    case E1_CMD_PRESET_NAME:
        if (c->n < 1 || c->n > (c->cmd == E1_CMD_LABEL ? 11 : 6))
            return E1_ERR_BAD_MSG;
        if (d[0] >= 16)
            return E1_ERR_BAD_ARG;
        for (int i = 1; i < c->n; i++)
            if (d[i] < 32 || d[i] > 126)
                return E1_ERR_BAD_ARG;
        return E1_OK;
    case E1_CMD_COLOUR:
        return c->n == 4 && d[0] < 16 ? E1_OK : c->n == 4 ? E1_ERR_BAD_ARG : E1_ERR_BAD_MSG;
    case E1_CMD_STATE_REQ:
    case E1_CMD_SAVE:
    case E1_CMD_HELLO:
    case E1_CMD_COMMIT:
        return c->n == 0 ? E1_OK : E1_ERR_BAD_MSG;
    case E1_CMD_READ:
    case E1_CMD_WRITE:
        return c->n >= 2 ? E1_OK : E1_ERR_BAD_MSG; /* the editor module checks the rest */
    default:
        return E1_ERR_BAD_CMD;
    }
}

int e1_proto_parse(const uint8_t *msg, int len, e1_cmd_t *cmd)
{
    cmd->cmd = 0;
    cmd->n = 0;
    if (len < 4 || msg[0] != 0xF0 || msg[1] != E1_SX_ID0 || msg[2] != E1_SX_ID1 || msg[3] != E1_SX_ID2)
        return 0;
    if (msg[len - 1] != 0xF7 || len < HDR + 1)
        return -E1_ERR_BAD_MSG;
    cmd->cmd = msg[4];
    if (cmd->cmd & 0x80)
        return -E1_ERR_BAD_MSG;
    int n = len - HDR - 1;
    if (n > (int)sizeof cmd->data)
        return -E1_ERR_BAD_MSG;
    for (int i = 0; i < n; i++) {
        if (msg[HDR + i] & 0x80)
            return -E1_ERR_BAD_MSG;
        cmd->data[i] = msg[HDR + i];
    }
    cmd->n = (uint8_t)n;
    int err = check(cmd);
    return err == E1_OK ? 1 : -err;
}

static int frame(uint8_t *out, uint8_t cmd, const uint8_t *data, int n)
{
    int k = 0;
    out[k++] = 0xF0;
    out[k++] = E1_SX_ID0;
    out[k++] = E1_SX_ID1;
    out[k++] = E1_SX_ID2;
    out[k++] = cmd & 127;
    for (int i = 0; i < n; i++)
        out[k++] = data[i] & 127;
    out[k++] = 0xF7;
    return k;
}

int e1_proto_ack(uint8_t *out, uint8_t cmd, uint8_t err)
{
    uint8_t d[2] = {cmd, err};
    return frame(out, E1_CMD_ACK, d, 2);
}

int e1_proto_state(uint8_t *out, const e1_state_t *st)
{
    uint8_t d[7] = {st->scene, st->page, st->preset, st->capture ? 1 : 0, st->playing ? 1 : 0,
                    st->unsaved ? 1 : 0, st->edits & 127u};
    return frame(out, E1_CMD_STATE, d, 7);
}

int e1_pack7(const uint8_t *raw, int n, uint8_t *out, int cap)
{
    int k = 0;
    for (int i = 0; i < n; i += 7) {
        int g = n - i < 7 ? n - i : 7;
        if (k + 1 + g > cap)
            return -1;
        uint8_t top = 0;
        for (int j = 0; j < g; j++)
            top |= (uint8_t)((raw[i + j] >> 7) << j);
        out[k++] = top;
        for (int j = 0; j < g; j++)
            out[k++] = raw[i + j] & 127;
    }
    return k;
}

int e1_unpack7(const uint8_t *enc, int n, uint8_t *out, int cap)
{
    int k = 0;
    for (int i = 0; i < n;) {
        uint8_t top = enc[i++];
        if (top & 0x80)
            return -1;
        int g = n - i < 7 ? n - i : 7;
        if (g == 0)
            return -1; /* a top-bits byte with no group after it */
        for (int j = 0; j < g; j++) {
            if (enc[i + j] & 0x80 || k >= cap)
                return -1;
            out[k++] = (uint8_t)(enc[i + j] | (((top >> j) & 1u) << 7));
        }
        i += g;
    }
    return k;
}

int e1_proto_packed(uint8_t *out, int cap, uint8_t cmd, const uint8_t *raw, int n)
{
    if (cap < 7)
        return 0;
    out[0] = 0xF0;
    out[1] = E1_SX_ID0;
    out[2] = E1_SX_ID1;
    out[3] = E1_SX_ID2;
    out[4] = cmd & 127;
    int k = e1_pack7(raw, n, out + 5, cap - 6);
    if (k < 0)
        return 0;
    out[5 + k] = 0xF7;
    return 6 + k;
}

int e1_proto_page_legacy(uint8_t *out, int page0)
{
    out[0] = 0xF0;
    out[1] = 0x7D;
    out[2] = 0x01;
    out[3] = (uint8_t)((page0 + 1) & 127);
    out[4] = 0xF7;
    return 5;
}
