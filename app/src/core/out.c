/* Compagnon core: MIDI out (out.h has the contract). After Swell's out.c. */
#include "out.h"

static uint8_t *cc(uint8_t *p, uint8_t ch, uint8_t num, uint8_t val)
{
    p[0] = (uint8_t)(0xB0 | (ch & 15));
    p[1] = num & 127;
    p[2] = val & 127;
    return p + 3;
}

int e1_out_msg(const e1_ctl_t *c, int s, uint16_t v, uint8_t *buf)
{
    const e1_scene_t *sc = c->scene;
    const e1_dest_t *x = &sc->ctl[s >> 1].dest[s & 1];
    uint8_t ch = e1_dest_channel(sc, s >> 1, s & 1), *p = buf;
    switch (x->type) {
    case E1_T_CC7:
        p = cc(p, ch, x->number, (uint8_t)v);
        break;
    case E1_T_CC14:
        /* MIDI 1.0: MSB first; a receiver zeroes its LSB on a new MSB */
        p = cc(p, ch, x->number, (uint8_t)(v >> 7));
        p = cc(p, ch, x->number2, (uint8_t)(v & 127));
        break;
    default:
        break;
    }
    return (int)(p - buf);
}

void e1_out_init(e1_out_t *o, uint32_t now_ms)
{
    uint8_t *b = (uint8_t *)o;
    for (unsigned i = 0; i < sizeof *o; i++)
        b[i] = 0;
    o->last_ms = now_ms;
    for (int p = 0; p < E1_OUT_PORTS; p++)
        o->budget[p] = E1_OUT_BURST;
}

static void refill(e1_out_t *o, uint32_t now_ms)
{
    uint32_t dt = now_ms - o->last_ms;
    o->last_ms = now_ms;
    if (dt > 1000u)
        dt = 1000u;
    for (int p = 0; p < E1_OUT_PORTS; p++) {
        uint32_t rate = p == 2 ? E1_OUT_RATE_USB : E1_OUT_RATE_TRS;
        uint32_t acc = dt * rate + o->frac[p];
        uint32_t b = o->budget[p] + acc / 1000u;
        o->frac[p] = acc % 1000u;
        if (b >= E1_OUT_BURST) {
            b = E1_OUT_BURST;
            o->frac[p] = 0;
        }
        o->budget[p] = b;
    }
}

static void latch(e1_out_t *o, e1_ctl_t *c)
{
    for (int w = 0; w < E1_BITWORDS; w++) {
        uint32_t d = c->dirty[w], f = c->force[w];
        c->dirty[w] = 0;
        c->force[w] = 0;
        for (int b = 0; d; b++, d >>= 1, f >>= 1) {
            if (!(d & 1u))
                continue;
            int s = w * 32 + b;
            if (!e1_dest_active(c->scene, s >> 1, s & 1)) {
                o->pend[s] = 0;
                continue;
            }
            uint16_t v = e1_pos_to_out(&c->scene->ctl[s >> 1].dest[s & 1], e1_ctl_snap(c->scene, s >> 1, c->pos[s]));
            if (v == c->known[s] && !(f & 1u))
                continue;
            o->owed[s] = v;
            o->pend[s] = e1_dest_ports(c->scene, s >> 1, s & 1);
            int t = s;
            do {
                c->known[t] = v;
                t = c->link_next[t];
            } while (t != s);
        }
    }
}

void e1_out_service(e1_out_t *o, e1_ctl_t *c, uint32_t now_ms, e1_write_fn write, void *ctx)
{
    refill(o, now_ms);
    latch(o, c);

    uint8_t blocked = 0, msg[8];
    int first_left = -1;
    for (int k = 0; k < E1_SLOTS && blocked != E1_PORT_ALL; k++) {
        int s = (o->rr + k) % E1_SLOTS;
        if (!o->pend[s])
            continue;
        if (!e1_dest_active(c->scene, s >> 1, s & 1)) { /* the mapping changed under it */
            o->pend[s] = 0;
            continue;
        }
        o->pend[s] &= e1_dest_ports(c->scene, s >> 1, s & 1);
        int len = e1_out_msg(c, s, o->owed[s], msg);
        for (int p = 0; p < E1_OUT_PORTS; p++) {
            uint8_t bit = (uint8_t)(1u << p);
            if (!(o->pend[s] & bit) || (blocked & bit))
                continue;
            if (o->budget[p] >= (uint32_t)len && write(ctx, p, msg, len)) {
                o->budget[p] -= (uint32_t)len;
                o->bytes_out[p] += (uint32_t)len;
                o->pend[s] &= (uint8_t)~bit;
            } else {
                blocked |= bit;
            }
        }
        if (o->pend[s] && first_left < 0)
            first_left = s;
    }
    if (first_left >= 0)
        o->rr = (uint16_t)first_left;
}

int e1_out_pending(const e1_out_t *o)
{
    int n = 0;
    for (int s = 0; s < E1_SLOTS; s++)
        n += o->pend[s] != 0;
    return n;
}
