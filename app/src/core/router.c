/* Compagnon core: the command router (router.h has the contract). */
#include "router.h"

void e1_router_init(e1_router_t *r, e1_ctl_t *ctl)
{
    uint8_t *b = (uint8_t *)r;
    for (unsigned i = 0; i < sizeof *r; i++)
        b[i] = 0;
    r->ctl = ctl;
    r->scenes = 1;
    r->preset = E1_NO_PRESET;
    r->bcast_due = 1; /* once at start, like knobOxPages' onInit */
}

static uint8_t colour7to8(uint8_t v)
{
    return (uint8_t)((v << 1) | (v >> 6)); /* 0 -> 0, 127 -> 255 */
}

uint8_t e1_router_cmd(e1_router_t *r, const e1_cmd_t *cmd)
{
    e1_ctl_t *c = r->ctl;
    const uint8_t *d = cmd->data;
    switch (cmd->cmd) {
    case E1_CMD_SCENE:
        if (d[0] >= r->scenes)
            return E1_ERR_NOT_YET;
        return E1_OK; /* already there: nothing is sent */
    case E1_CMD_PAGE:
        e1_router_events(r, e1_ctl_set_page(c, d[0]));
        return E1_OK;
    case E1_CMD_LABEL: {
        char *l = c->scene->ctl[c->page * E1_ENCODERS + d[0]].label;
        int i = 0;
        for (; i < E1_LABEL_LEN && i + 1 < cmd->n; i++)
            l[i] = (char)d[i + 1];
        for (; i < E1_LABEL_LEN; i++)
            l[i] = 0;
        r->edited = 1;
        return E1_OK;
    }
    case E1_CMD_COLOUR: {
        uint8_t *rgb = c->scene->ctl[c->page * E1_ENCODERS + d[0]].rgb;
        for (int k = 0; k < 3; k++)
            rgb[k] = colour7to8(d[1 + k]);
        r->edited = 1;
        return E1_OK;
    }
    case E1_CMD_STATE_REQ:
        r->state_forced = 1;
        return E1_OK;
    case E1_CMD_CAPTURE:
    case E1_CMD_PLAY:
    case E1_CMD_CLEAR:
        if (!r->loop)
            return E1_ERR_NOT_YET;
        if (cmd->cmd == E1_CMD_CAPTURE)
            e1_loop_capture(r->loop, d[0]);
        else if (cmd->cmd == E1_CMD_PLAY)
            e1_loop_play(r->loop, d[0]);
        else
            e1_loop_clear(r->loop, d[0] == 0x7F ? -1 : c->page * E1_ENCODERS + d[0]);
        return E1_OK;
    case E1_CMD_SNAP_STORE:
    case E1_CMD_RANDOM:
    case E1_CMD_RAND_AMOUNT:
    case E1_CMD_MORPH:
        if (!r->perf)
            return E1_ERR_NOT_YET;
        if (cmd->cmd == E1_CMD_SNAP_STORE)
            e1_snap_store(r->perf, c->page, d[0]);
        else if (cmd->cmd == E1_CMD_RANDOM)
            e1_rand_fire(r->perf, c->page);
        else if (cmd->cmd == E1_CMD_RAND_AMOUNT)
            e1_rand_amount(r->perf, c->page, d[0] | d[1] << 7);
        else
            e1_snap_morph(r->perf, c->page, (uint16_t)(((uint32_t)d[0] * E1_VMAX + 63u) / 127u));
        return E1_OK;
    case E1_CMD_PRESET_NAME: /* saved with snaps.bin */
        if (!r->perf)
            return E1_ERR_NOT_YET;
        e1_preset_name_set(r->perf, d[0], d + 1, cmd->n - 1);
        return E1_OK;
    case E1_CMD_PRESET_LOAD:
    case E1_CMD_PRESET_STORE:
        return E1_ERR_NOT_YET; /* the app's (files) */
    default:
        return E1_ERR_BAD_CMD;
    }
}

/* Relative CC (2's complement): 1-63 up, 65-127 down, 0 / 64 nothing. */
static int rel(uint8_t v)
{
    return v == 0 || v == 64 ? 0 : v < 64 ? v : (int)v - 128;
}

uint32_t e1_router_events(e1_router_t *r, uint32_t ev)
{
    if (ev & E1_EV_PAGE)
        r->bcast_due = 1;
    if (!(ev & E1_EV_REMOTE))
        return 0;
    uint8_t cc = r->ctl->remote_cc, v = r->ctl->remote_val;
    int page = r->ctl->page;
    e1_perf_t *P = r->perf;
    if (cc == 115) /* absolute: 0 is A */
        return P ? e1_snap_morph(P, page, (uint16_t)(((uint32_t)v * E1_VMAX + 63u) / 127u)) : 0;
    if (!v)
        return 0;
    switch (cc) {
    case 109:
    case 110:
    case 111:
        if (!r->loop)
            return 0;
        if (cc == 109)
            e1_loop_capture(r->loop, 2);
        else if (cc == 110)
            e1_loop_play(r->loop, 2);
        else
            e1_loop_clear(r->loop, -1);
        return 0;
    case 102:
    case 103:
        return P ? e1_snap_store(P, page, cc - 102) : 0;
    case 108:
        return P ? e1_rand_fire(P, page) : 0;
    case 112:
        if (P)
            e1_rand_amount(P, page, r->ctl->scene->page[page].rnd_amt + rel(v));
        return 0;
    case 114:
        return P ? e1_snap_nudge(P, page, rel(v)) : 0;
    default:
        return 0; /* 104-107, 113: the app's (presets); 116 / 117: the app's (held) */
    }
}

int e1_router_state_due(e1_router_t *r, e1_state_t *st)
{
    st->scene = r->scene;
    st->page = r->ctl->page;
    st->preset = r->preset;
    st->capture = r->loop ? r->loop->capture : 0;
    st->playing = r->loop ? r->loop->playing : 0;
    st->unsaved = r->unsaved;
    st->edits = r->edits;
    if (r->state_forced)
        return 1;
    if (r->ctl->scene->state_ask) /* the scene says: only when asked */
        return 0;
    if (!r->state_valid)
        return 1;
    const e1_state_t *l = &r->last_sent;
    return l->scene != st->scene || l->page != st->page || l->preset != st->preset ||
           l->capture != st->capture || l->playing != st->playing || l->unsaved != st->unsaved ||
           l->edits != st->edits;
}

void e1_router_state_sent(e1_router_t *r, const e1_state_t *st)
{
    r->last_sent = *st;
    r->state_valid = 1;
    r->state_forced = 0;
}
