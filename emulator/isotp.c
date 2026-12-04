#include "isotp.h"

#include <string.h>

#define PCI_SF 0x00u
#define PCI_FF 0x10u
#define PCI_CF 0x20u
#define PCI_FC 0x30u
#define FC_CTS 0u
#define FC_WAIT 1u
#define FC_OVERFLOW 2u
#define SF_MAX 7u
#define FF_DATA 6u
#define CF_DATA 7u
#define STMIN_MAX_MS 127u
/* ISO 15765-2: STmin 0xF1 + n, n = 0..8, means (n + 1) * 100 us. */
#define STMIN_US_FIRST 0xF1u
#define STMIN_US_STEPS 9u

unsigned isotp_stmin_ms(uint8_t stmin)
{
    if (stmin <= STMIN_MAX_MS) return stmin;
    if (stmin >= STMIN_US_FIRST && stmin < STMIN_US_FIRST + STMIN_US_STEPS) return 1;
    return STMIN_MAX_MS;
}

static void frame(isotp_tx *t, const uint8_t *head, size_t head_len, const uint8_t *body, size_t body_len)
{
    uint8_t d[8];
    memset(d, t->pad, sizeof d);
    memcpy(d, head, head_len);
    memcpy(d + head_len, body, body_len);
    t->send(t->id, d, t->ctx);
}

bool isotp_start(isotp_tx *t, uint32_t id, const uint8_t *data, size_t size, uint8_t pad, uint64_t now,
                 isotp_send_fn send, void *ctx)
{
    t->st = ISOTP_IDLE;
    if (size == 0 || size > ISOTP_MAX) return false;
    t->id = id;
    t->pad = pad;
    t->send = send;
    t->ctx = ctx;
    if (size <= SF_MAX) {
        const uint8_t pci = (uint8_t)(PCI_SF | size);
        frame(t, &pci, 1, data, size);
        return true;
    }
    memcpy(t->data, data, size);
    t->size = size;
    const uint8_t ff[2] = {(uint8_t)(PCI_FF | (size >> 8)), (uint8_t)size};
    frame(t, ff, 2, data, FF_DATA);
    t->offset = FF_DATA;
    t->sn = 1;
    t->st = ISOTP_WAIT_FC;
    t->deadline = now + ISOTP_N_BS_MS;
    return true;
}

void isotp_on_flow_control(isotp_tx *t, const uint8_t *d, size_t len, uint64_t now)
{
    if (t->st != ISOTP_WAIT_FC || len < 3 || (d[0] & 0xF0) != PCI_FC) return;
    switch (d[0] & 0x0F) {
    case FC_CTS:
        t->block = d[1];
        t->stmin_ms = isotp_stmin_ms(d[2]);
        t->st = ISOTP_SENDING;
        t->due = now; /* the first consecutive frame needs no STmin */
        break;
    case FC_WAIT:
        t->deadline = now + ISOTP_N_BS_MS;
        break;
    case FC_OVERFLOW:
    default:
        t->st = ISOTP_IDLE;
        break;
    }
}

void isotp_tick(isotp_tx *t, uint64_t now)
{
    if (t->st == ISOTP_WAIT_FC && now >= t->deadline) {
        t->st = ISOTP_IDLE;
        return;
    }
    /* With STmin 0 the whole block goes at once. */
    while (t->st == ISOTP_SENDING && now >= t->due) {
        size_t n = t->size - t->offset < CF_DATA ? t->size - t->offset : CF_DATA;
        const uint8_t pci = (uint8_t)(PCI_CF | t->sn);
        frame(t, &pci, 1, t->data + t->offset, n);
        t->offset += n;
        t->sn = (uint8_t)((t->sn + 1) & 0x0F);
        if (t->offset >= t->size) {
            t->st = ISOTP_IDLE;
        } else if (t->block && --t->block == 0) {
            t->st = ISOTP_WAIT_FC;
            t->deadline = now + ISOTP_N_BS_MS;
        } else {
            t->due = now + t->stmin_ms;
            if (t->stmin_ms) break;
        }
    }
}
