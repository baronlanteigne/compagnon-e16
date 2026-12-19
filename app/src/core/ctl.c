/* Compagnon core: the controller (ctl.h has the contract). */
#include "ctl.h"

#define NO_LINK 0xFFFFu
#define NO_BANK 0xFFu

static const e1_dest_t *dest_of(const e1_ctl_t *c, int slot)
{
    return &c->scene->ctl[slot >> 1].dest[slot & 1];
}

static int slot_active(const e1_ctl_t *c, int slot)
{
    return e1_dest_active(c->scene, slot >> 1, slot & 1);
}

static int is_swap(const e1_ctl_t *c, int ctl)
{
    return c->scene->ctl[ctl].push == E1_PUSH_SWAP;
}

int e1_ctl_shown_dest(const e1_ctl_t *c, int ctl)
{
    return is_swap(c, ctl) ? (c->active[ctl] & 1) : 0;
}

static int same_dest(const e1_ctl_t *c, int a, int b)
{
    const e1_scene_t *s = c->scene;
    const e1_dest_t *x = dest_of(c, a), *y = dest_of(c, b);
    if (!slot_active(c, a) || !slot_active(c, b) || x->type != y->type)
        return 0;
    if (e1_dest_channel(s, a >> 1, a & 1) != e1_dest_channel(s, b >> 1, b & 1))
        return 0;
    if (x->number != y->number)
        return 0;
    if (x->type == E1_T_CC14 && x->number2 != y->number2)
        return 0;
    return 1;
}

static void build_links(e1_ctl_t *c)
{
    for (int s = 0; s < E1_SLOTS; s++)
        c->link_next[s] = NO_LINK;
    for (int s = 0; s < E1_SLOTS; s++) {
        if (c->link_next[s] != NO_LINK)
            continue;
        int prev = s;
        if (slot_active(c, s)) {
            for (int t = s + 1; t < E1_SLOTS; t++) {
                if (c->link_next[t] == NO_LINK && same_dest(c, s, t)) {
                    c->link_next[prev] = (uint16_t)t;
                    prev = t;
                }
            }
        }
        c->link_next[prev] = (uint16_t)s;
    }
}

void e1_ctl_remap(e1_ctl_t *c)
{
    build_links(c);
    for (int s = 0; s < E1_SLOTS; s++)
        c->known[s] = E1_UNKNOWN;
}

void e1_ctl_init(e1_ctl_t *c, e1_scene_t *scene)
{
    uint8_t *b = (uint8_t *)c;
    for (unsigned i = 0; i < sizeof *c; i++)
        b[i] = 0;
    c->scene = scene;
    c->bank = NO_BANK;
    for (int k = 0; k < E1_CONTROLS; k++) {
        const e1_control_t *ctl = &scene->ctl[k];
        if (is_swap(c, k)) {
            for (int d = 0; d < E1_DESTS; d++)
                c->pos[k * 2 + d] = e1_out_to_pos(&ctl->dest[d], ctl->dest[d].anchor);
        } else {
            uint16_t p = e1_out_to_pos(&ctl->dest[0], ctl->dest[0].anchor);
            c->pos[k * 2] = c->pos[k * 2 + 1] = p;
        }
    }
    e1_ctl_remap(c);
}

/* Sets a slot's position; a shared (non-SWAP) control's other slot too. */
static void put_pos(e1_ctl_t *c, int slot, uint16_t pos)
{
    c->pos[slot] = pos;
    if (!is_swap(c, slot >> 1))
        c->pos[slot ^ 1] = pos;
}

/* Every other slot in slot's ring takes output value out, unsent. */
static void link_out(e1_ctl_t *c, int slot, uint16_t out)
{
    for (int t = c->link_next[slot]; t != slot; t = c->link_next[t]) {
        c->pos[t] = e1_out_to_pos(dest_of(c, t), out);
        e1_bit_set(c->moved, t);
    }
}

/* A position set by hand (turn, push, SysEx): owed, and the rings follow. */
static uint32_t set_from_hand(e1_ctl_t *c, int ctl, int d, uint16_t pos)
{
    int first = ctl * 2, last = ctl * 2 + 1;
    if (is_swap(c, ctl))
        first = last = ctl * 2 + d;
    for (int s = first; s <= last; s++) {
        c->pos[s] = pos;
        e1_bit_set(c->moved, s);
        if (slot_active(c, s)) {
            e1_bit_set(c->dirty, s);
            link_out(c, s, e1_pos_to_out(dest_of(c, s), e1_ctl_snap(c->scene, ctl, pos)));
        }
    }
    return E1_EV_VALUES;
}

/* Fine's grid: the output values of the finest dest a turn moves (the
 * widest |max - min|); a special knob, or nothing active: 1024. */
static int32_t fine_span(const e1_ctl_t *c, int ctl, int d)
{
    int32_t best = 0;
    if (c->scene->ctl[ctl].special == E1_SP_NONE) {
        int first = ctl * 2, last = ctl * 2 + 1;
        if (is_swap(c, ctl))
            first = last = ctl * 2 + d;
        for (int s = first; s <= last; s++) {
            if (!slot_active(c, s))
                continue;
            const e1_dest_t *x = dest_of(c, s);
            int32_t span = (int32_t)x->max - (int32_t)x->min;
            if (span < 0)
                span = -span;
            if (span > best)
                best = span;
        }
    }
    return best ? best : 1024;
}

uint32_t e1_ctl_turn(e1_ctl_t *c, int enc, int steps, uint32_t now_ms)
{
    if (enc < 0 || enc >= E1_ENCODERS || steps == 0)
        return 0;
    int ctl = c->page * E1_ENCODERS + enc;
    int d = e1_ctl_shown_dest(c, ctl);
    uint8_t mode = e1_ctl_accel(c->scene, ctl);
    int32_t p = (int32_t)c->pos[ctl * 2 + d];
    int n = e1_ctl_steps(c->scene, ctl);
    if (n) { /* E1_STEP_TURN encoder steps a state; a change of direction starts over */
        int32_t a = c->step_acc[enc];
        if ((a > 0 && steps < 0) || (a < 0 && steps > 0))
            a = 0;
        a += steps;
        int32_t move = a / E1_STEP_TURN;
        c->step_acc[enc] = (int8_t)(a - move * E1_STEP_TURN);
        if (!move)
            return 0;
        int32_t st = e1_step_of(n, (uint16_t)p) + move;
        p = e1_step_pos(n, st < 0 ? 0 : st >= n ? n - 1 : (int)st);
    } else if (E1_ACC_IS_FINE(mode)) { /* in the finest dest's output values, back onto its grid */
        int32_t span = fine_span(c, ctl, d);
        int32_t v = (p * span + (int32_t)E1_VMAX / 2) / (int32_t)E1_VMAX;
        v += e1_accel_fine(&c->acc[enc], mode, steps, now_ms, span);
        if (v < 0)
            v = 0;
        if (v > span)
            v = span;
        p = (v * (int32_t)E1_VMAX + span / 2) / span;
    } else {
        p += e1_accel_delta(&c->acc[enc], mode, steps, now_ms);
    }
    if (p < 0)
        p = 0;
    if (p > (int32_t)E1_VMAX)
        p = (int32_t)E1_VMAX;
    if ((uint16_t)p == c->pos[ctl * 2 + d])
        return 0;
    return set_from_hand(c, ctl, d, (uint16_t)p);
}

uint32_t e1_ctl_push(e1_ctl_t *c, int enc)
{
    if (enc < 0 || enc >= E1_ENCODERS)
        return 0;
    int ctl = c->page * E1_ENCODERS + enc;
    const e1_control_t *k = &c->scene->ctl[ctl];
    if (k->push == E1_PUSH_SWAP) {
        c->active[ctl] ^= 1u;
        return E1_EV_VALUES;
    }
    if (k->push == E1_PUSH_NEXT) {
        int d = e1_ctl_shown_dest(c, ctl), n = e1_ctl_steps(c->scene, ctl);
        uint16_t pos = c->pos[ctl * 2 + d];
        if (n)
            return set_from_hand(c, ctl, d, e1_step_pos(n, (e1_step_of(n, pos) + 1) % n));
        return set_from_hand(c, ctl, d, pos > E1_VMAX / 2 ? 0 : (uint16_t)E1_VMAX);
    }
    if (k->push == E1_PUSH_ANCHOR) {
        int d = e1_ctl_shown_dest(c, ctl);
        const e1_dest_t *x = &k->dest[d];
        return set_from_hand(c, ctl, d, e1_out_to_pos(x, x->anchor));
    }
    return 0;
}

int e1_ctl_push_cc(e1_ctl_t *c, int ctl, uint8_t msg[3])
{
    if (ctl < 0 || ctl >= E1_CONTROLS)
        return -1;
    const e1_control_t *k = &c->scene->ctl[ctl];
    if (!E1_PUSH_IS_CC(k->push) || k->special != E1_SP_NONE)
        return -1;
    int on = 1;
    if (k->push == E1_PUSH_CC_TOG)
        on = (c->active[ctl] ^= 1u) & 1u;
    msg[0] = (uint8_t)(0xB0u | e1_push_channel(c->scene, ctl));
    msg[1] = k->push_cc & 127u;
    msg[2] = on ? 127u : 0u;
    return e1_push_ports(c->scene, ctl);
}

uint32_t e1_ctl_set_out(e1_ctl_t *c, int ctl, int d, uint16_t out)
{
    if (ctl < 0 || ctl >= E1_CONTROLS || d >= E1_DESTS)
        return 0;
    if (d < 0)
        d = e1_ctl_shown_dest(c, ctl);
    return set_from_hand(c, ctl, d, e1_out_to_pos(&c->scene->ctl[ctl].dest[d], out));
}

uint32_t e1_ctl_set_pos(e1_ctl_t *c, int ctl, int d, uint16_t pos)
{
    if (ctl < 0 || ctl >= E1_CONTROLS)
        return 0;
    d = is_swap(c, ctl) ? (d & 1) : 0;
    if (pos > E1_VMAX)
        pos = E1_VMAX;
    if (c->pos[ctl * 2 + d] == pos)
        return 0;
    return set_from_hand(c, ctl, d, pos);
}

static void transmit(e1_ctl_t *c, int first, int n)
{
    for (int ctl = first; ctl < first + n; ctl++) {
        for (int d = 0; d < E1_DESTS; d++) {
            int s = ctl * 2 + d;
            if (is_swap(c, ctl) && d != (c->active[ctl] & 1))
                continue;
            if (slot_active(c, s)) {
                e1_bit_set(c->dirty, s);
                e1_bit_set(c->force, s);
            }
        }
    }
}

void e1_ctl_transmit_page(e1_ctl_t *c)
{
    transmit(c, c->page * E1_ENCODERS, E1_ENCODERS);
}

void e1_ctl_transmit_all(e1_ctl_t *c)
{
    transmit(c, 0, E1_CONTROLS);
}

uint32_t e1_ctl_set_page(e1_ctl_t *c, int page)
{
    if (page < 0 || page >= E1_PAGES || page == c->page)
        return 0;
    c->page = (uint8_t)page;
    for (int e = 0; e < E1_ENCODERS; e++) {
        e1_accel_reset(&c->acc[e]);
        c->step_acc[e] = 0;
    }
    if (c->scene->tx_page)
        e1_ctl_transmit_page(c);
    return E1_EV_PAGE | E1_EV_VALUES;
}

static uint32_t feedback(e1_ctl_t *c, uint8_t ch, uint8_t cc, uint8_t val)
{
    const e1_scene_t *s = c->scene;
    uint32_t ev = 0;
    for (int slot = 0; slot < E1_SLOTS; slot++) {
        const e1_dest_t *x = dest_of(c, slot);
        if (x->type == E1_T_OFF || !slot_active(c, slot))
            continue;
        if (e1_dest_channel(s, slot >> 1, slot & 1) != ch)
            continue;
        uint16_t out;
        if (x->type == E1_T_CC7) {
            if (x->number != cc)
                continue;
            out = val;
        } else if (x->type == E1_T_CC14) {
            if (x->number == cc) {
                c->fb_hi[slot] = val;
                c->fb_lo[slot] = 0; /* MIDI 1.0: a new MSB zeroes the LSB */
            } else if (x->number2 == cc) {
                c->fb_lo[slot] = val;
            } else {
                continue;
            }
            out = (uint16_t)((c->fb_hi[slot] << 7) | c->fb_lo[slot]);
        } else {
            continue;
        }
        put_pos(c, slot, e1_out_to_pos(x, out));
        c->known[slot] = out;
        ev = E1_EV_VALUES;
    }
    return ev;
}

uint32_t e1_ctl_midi_in(e1_ctl_t *c, const uint8_t *msg, int len)
{
    if (len < 2)
        return 0;
    uint8_t kind = msg[0] & 0xF0, ch = msg[0] & 0x0F;
    uint8_t pc_ch = c->scene->pc_channel;
    int on_pc = pc_ch >= 1 && pc_ch <= 16 && ch == pc_ch - 1;
    if (kind == 0xB0 && len >= 3) {
        if (on_pc && msg[1] == 0) { /* Bank Select MSB: the scene, applied with the next PC */
            c->bank = msg[2] & 127;
            return 0;
        }
        if (on_pc && msg[1] >= E1_REMOTE_FIRST && msg[1] <= E1_REMOTE_LAST) {
            c->remote_cc = msg[1];
            c->remote_val = msg[2] & 127;
            return E1_EV_REMOTE;
        }
        return feedback(c, ch, msg[1] & 127, msg[2] & 127);
    }
    if (kind == 0xC0 && on_pc) {
        uint32_t ev = 0;
        if (c->bank != NO_BANK && c->bank != c->scene_req) {
            c->scene_req = c->bank;
            ev |= E1_EV_SCENE;
        }
        if (msg[1] < E1_PAGES)
            ev |= e1_ctl_set_page(c, msg[1]);
        return ev;
    }
    return 0;
}
