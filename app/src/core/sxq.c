/* Compagnon core: outgoing SysEx queue (sxq.h has the contract). */
#include "sxq.h"
#include "proto.h"

#define SKIP 0xFFu /* a port byte that means "the rest of the ring is empty: go to 0" */

void e1_sxq_init(e1_sxq_t *q)
{
    q->head = q->tail = q->used = 0;
    q->dropped = 0;
}

int e1_sxq_put(e1_sxq_t *q, uint8_t port, const uint8_t *m, int n)
{
    if (n < 1 || n > E1_PROTO_MAX || port == SKIP) {
        q->dropped++;
        return 0;
    }
    unsigned need = 2u + (unsigned)n, pad = 0;
    if (!q->used)
        q->head = q->tail = 0; /* empty: from the start, so nothing needs to wrap */
    if (q->head + need > E1_SXQ_BYTES)
        pad = E1_SXQ_BYTES - q->head; /* never split: skip the end */
    if (q->used + pad + need > E1_SXQ_BYTES) {
        q->dropped++;
        return 0;
    }
    if (pad) {
        q->buf[q->head] = SKIP;
        q->used = (uint16_t)(q->used + pad);
        q->head = 0;
    }
    uint8_t *e = q->buf + q->head;
    e[0] = port;
    e[1] = (uint8_t)n;
    for (int k = 0; k < n; k++)
        e[2 + k] = m[k];
    q->head = (uint16_t)((q->head + need) % E1_SXQ_BYTES);
    q->used = (uint16_t)(q->used + need);
    return 1;
}

int e1_sxq_front(e1_sxq_t *q, uint8_t *port, const uint8_t **m, int *n)
{
    if (q->used && q->buf[q->tail] == SKIP) {
        q->used = (uint16_t)(q->used - (E1_SXQ_BYTES - q->tail));
        q->tail = 0;
    }
    if (!q->used)
        return 0;
    const uint8_t *e = q->buf + q->tail;
    *port = e[0];
    *n = e[1];
    *m = e + 2;
    return 1;
}

void e1_sxq_pop(e1_sxq_t *q)
{
    uint8_t port;
    const uint8_t *m;
    int n;
    if (!e1_sxq_front(q, &port, &m, &n))
        return;
    unsigned need = 2u + (unsigned)n;
    q->tail = (uint16_t)((q->tail + need) % E1_SXQ_BYTES);
    q->used = (uint16_t)(q->used - need);
}
