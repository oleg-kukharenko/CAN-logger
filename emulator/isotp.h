/* ISO 15765-2 (ISO-TP) sender for one message at a time, as an OBD-II ECU
 * needs it (ISO 15765-4): a single frame when the data fits in 7 bytes,
 * otherwise a first frame, a wait for the tester's flow control, then
 * consecutive frames honouring its block size and STmin. Every frame has 8
 * data bytes, the unused ones set to the padding byte.
 *
 * Pure state machine: time comes in as an argument and frames go out through
 * a callback, so unit tests drive it without a bus. */
#ifndef ISOTP_H
#define ISOTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ISOTP_MAX 4095u      /* 12-bit length of a first frame */
#define ISOTP_N_BS_MS 1000u  /* ISO 15765-2: wait for a flow control frame */

typedef void (*isotp_send_fn)(uint32_t id, const uint8_t data[8], void *ctx);

typedef enum { ISOTP_IDLE, ISOTP_WAIT_FC, ISOTP_SENDING } isotp_state;

typedef struct {
    isotp_state st;
    uint32_t id;
    uint8_t pad;
    uint8_t data[ISOTP_MAX];
    size_t size, offset;   /* bytes sent so far */
    uint8_t sn;            /* sequence number of the next consecutive frame */
    unsigned block;        /* consecutive frames left in this block; 0: no limit */
    unsigned stmin_ms;
    uint64_t due;          /* next consecutive frame */
    uint64_t deadline;     /* flow control expected by then */
    isotp_send_fn send;
    void *ctx;
} isotp_tx;

/* Starts sending `size` bytes (1..ISOTP_MAX) from `id`; a session in progress
 * is dropped. Returns false if the size is out of range. A single frame goes
 * at once and leaves the sender idle. */
bool isotp_start(isotp_tx *t, uint32_t id, const uint8_t *data, size_t size, uint8_t pad, uint64_t now,
                 isotp_send_fn send, void *ctx);

/* A flow control frame from the tester (`len` data bytes). */
void isotp_on_flow_control(isotp_tx *t, const uint8_t *d, size_t len, uint64_t now);

/* Sends what is due; drops the session when the flow control is late. */
void isotp_tick(isotp_tx *t, uint64_t now);

/* STmin byte of a flow control frame in whole milliseconds, never shorter than
 * asked: 0x00-0x7F ms; 0xF1 + n (n = 0..8, 100-900 us) -> 1 ms; reserved -> 127 ms. */
unsigned isotp_stmin_ms(uint8_t stmin);

#ifdef __cplusplus
}
#endif
#endif
