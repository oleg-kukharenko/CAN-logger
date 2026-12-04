#include "obd.h"

#include <string.h>

#define SERVICE_CURRENT 0x01u
#define SERVICE_STORED 0x03u
#define SERVICE_CLEAR 0x04u
#define SERVICE_PENDING 0x07u
#define SERVICE_VEHICLE 0x09u
#define POSITIVE 0x40u /* added to the service byte in an answer */
#define VEHICLE_PIDS_SUPPORTED 0x00u
#define VEHICLE_VIN 0x02u
#define VIN_ITEMS 1u /* service 09 PID 02: number of data items */
#define PIDS_PER_BITMAP 0x20u
#define DTC_COUNT_MAX 0x7Fu

/* What service 01 answers: PID and data length. The bitmaps (00, 20, ...,
 * A0) are in the table too: each says which of the next 32 PIDs exist, and
 * its own last bit announces the next bitmap. */
typedef struct {
    uint8_t pid;
    uint8_t len;
} pid_def;

static const pid_def PIDS[] = {
    {0x00, 4}, {0x01, 4}, {0x05, 1}, {0x0C, 2}, {0x0D, 1}, {0x1F, 2}, {0x20, 4}, {0x2F, 1},
    {0x40, 4}, {0x5E, 2}, {0x60, 4}, {0x80, 4}, {0xA0, 4}, {0xA6, 4},
};
#define PID_COUNT (sizeof PIDS / sizeof PIDS[0])

static const pid_def *find_pid(uint8_t pid)
{
    for (size_t i = 0; i < PID_COUNT; i++)
        if (PIDS[i].pid == pid) return &PIDS[i];
    return NULL;
}

bool obd_pid_supported(uint8_t pid) { return find_pid(pid) != NULL; }

/* Rounded, clamped to 0..max. */
static uint32_t raw(double value, double max)
{
    if (!(value > 0)) return 0;
    if (value > max) value = max;
    return (uint32_t)(value + 0.5);
}

static void put_be(uint8_t *p, uint32_t v, unsigned len)
{
    for (unsigned i = 0; i < len; i++) p[i] = (uint8_t)(v >> (8 * (len - 1 - i)));
}

/* Bitmap of the PIDs base+1 .. base+0x20 that `supported` accepts. */
static uint32_t bitmap(uint8_t base, bool (*supported)(uint8_t))
{
    uint32_t bits = 0;
    for (unsigned i = 0; i < PIDS_PER_BITMAP; i++)
        if (supported((uint8_t)(base + 1 + i))) bits |= 1u << (31 - i);
    return bits;
}

static void pid_data(const obd_state *s, uint8_t pid, uint8_t *p)
{
    switch (pid) {
    case 0x01: /* monitor status: MIL and number of stored codes, readiness */
        p[0] = (uint8_t)((s->mil ? 0x80 : 0) |
                         (s->stored_count > DTC_COUNT_MAX ? DTC_COUNT_MAX : s->stored_count));
        memcpy(p + 1, s->readiness, 3);
        break;
    case 0x05: p[0] = (uint8_t)raw(s->coolant_c + 40, 255); break;       /* A - 40 °C */
    case 0x0C: put_be(p, raw(s->rpm * 4, 0xFFFF), 2); break;              /* (256A+B)/4 rpm */
    case 0x0D: p[0] = (uint8_t)raw(s->kmh, 255); break;                   /* A km/h */
    case 0x1F: put_be(p, raw(s->run_s, 0xFFFF), 2); break;                /* s since start */
    case 0x2F: p[0] = (uint8_t)raw(s->fuel_level_pct * 255 / 100, 255); break; /* 100A/255 % */
    case 0x5E: put_be(p, raw(s->fuel_rate_lph * 20, 0xFFFF), 2); break;   /* (256A+B)/20 L/h */
    case 0xA6: put_be(p, raw(s->odometer_km * 10, 0xFFFFFFFFu), 4); break; /* /10 km */
    default: put_be(p, bitmap(pid, obd_pid_supported), 4); break;          /* 00, 20, ... */
    }
}

static bool vehicle_pid_supported(uint8_t pid) { return pid == VEHICLE_VIN; }

static size_t codes(uint8_t service, const uint16_t *list, unsigned count, uint8_t *out, size_t cap)
{
    size_t size = 2 + 2 * (size_t)count;
    if (size > cap) return 0;
    out[0] = (uint8_t)(service + POSITIVE);
    out[1] = (uint8_t)count;
    for (unsigned i = 0; i < count; i++) put_be(out + 2 + 2 * i, list[i], 2);
    return size;
}

size_t obd_answer(const obd_state *s, const uint8_t *req, size_t len, uint8_t *out, size_t cap)
{
    if (len < 1 || cap < 1) return 0;
    const uint8_t service = req[0];
    out[0] = (uint8_t)(service + POSITIVE);
    switch (service) {
    case SERVICE_CURRENT: {
        size_t at = 1;
        for (size_t i = 1; i < len && i <= OBD_PIDS_PER_REQUEST; i++) {
            const pid_def *pid = find_pid(req[i]);
            if (!pid || at + 1 + pid->len > cap) continue;
            out[at] = pid->pid;
            pid_data(s, pid->pid, out + at + 1);
            at += 1 + pid->len;
        }
        return at > 1 ? at : 0;
    }
    case SERVICE_STORED: return codes(service, s->stored, s->stored_count, out, cap);
    case SERVICE_PENDING: return codes(service, s->pending, s->pending_count, out, cap);
    case SERVICE_CLEAR: return 1;
    case SERVICE_VEHICLE:
        if (len < 2) return 0;
        if (req[1] == VEHICLE_PIDS_SUPPORTED && cap >= 6) {
            out[1] = VEHICLE_PIDS_SUPPORTED;
            put_be(out + 2, bitmap(0, vehicle_pid_supported), 4);
            return 6;
        }
        if (req[1] == VEHICLE_VIN) {
            size_t n = strlen(s->vin);
            if (3 + n > cap) return 0;
            out[1] = VEHICLE_VIN;
            out[2] = VIN_ITEMS;
            memcpy(out + 3, s->vin, n);
            return 3 + n;
        }
        return 0;
    default: return 0;
    }
}
