/*
 * Compagnon core: outgoing SysEx, kept in order until the port takes it.
 *
 * Messages are packed into one byte ring (port, length, bytes), never
 * split: one that doesn't fit before the end leaves a skip marker there
 * and starts again at 0. Most messages are 5-12 bytes (ACK, STATE, page);
 * the editor's chunks are the longest (E1_PROTO_MAX), and the editor waits
 * for each one, so 384 bytes hold two of those or ~30 small ones (eight
 * fixed 160-byte slots took 1280).
 *
 * Portable C99: <stdint.h> only, no malloc, no hardware.
 */
#ifndef E1_SXQ_H
#define E1_SXQ_H
#include <stdint.h>

#define E1_SXQ_BYTES 384u

typedef struct {
    uint8_t buf[E1_SXQ_BYTES];
    uint16_t head, tail, used; /* byte offsets; used counts skipped ends too */
    uint32_t dropped;          /* messages that found no room (or were too long) */
} e1_sxq_t;

void e1_sxq_init(e1_sxq_t *q);
/* Queues n bytes (1..E1_PROTO_MAX) for port (0..254): 1, or 0 if dropped. */
int e1_sxq_put(e1_sxq_t *q, uint8_t port, const uint8_t *m, int n);
/* The oldest message: 1 with its port, bytes and length, 0 if empty.
 * It stays queued until e1_sxq_pop(). */
int e1_sxq_front(e1_sxq_t *q, uint8_t *port, const uint8_t **m, int *n);
void e1_sxq_pop(e1_sxq_t *q);

#endif
