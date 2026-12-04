/* ecu-sim: J1939 engine ECU simulator, one per bus of a scenario
 * (emulator/README.md). Runs in normal mode, so it also acknowledges the
 * frames of the bus:
 *
 *   ecu-sim --config FILE --bus NAME --interface IF --control-fifo PATH
 *   ecu-sim --config FILE --check-config
 *
 * Settings: the ecu_sim section of bus NAME in FILE (config/emulator.yaml):
 * addresses, engine hours, VIN, component and software identification,
 * distance, DM1 and DM2 codes, fuel totals, periods.
 *
 * Answers requests (PGN 59904):
 *   65253 engine hours      single frame, engine_hours at 0.05 h/bit
 *   65248 distance (VD)     the last VD seen on the bus (the generator sends it), else distance_km
 *   65217 distance (VDHR)   the same total in 5 m units
 *   65260 VIN               vin + '*'
 *   65259 CI                make*model*serial number*unit number*
 *   65242 SOFT              number of fields, then each field + '*'
 *   65227 DM2               lamps + previously active codes (DM1 layout)
 *   other PGN               NACK (PGN 59392) when addressed, silence when broadcast
 * The last four are built once (ecu_payloads.c) and share one path: a single
 * frame when they fit in 8 bytes, otherwise BAM on a broadcast request and
 * RTS/CTS on an addressed one, packets answer_packet_gap_ms apart.
 * Sends DM1 (PGN 65226) once per dm1.period_ms (0: never): all codes through
 * BAM, or the first code in a single frame when there is one code or after
 * "dm1 short".
 * One BAM and one RTS/CTS session at a time from this address, the two in
 * parallel; further sessions wait in a queue. Control FIFO commands (one per
 * line, each logged):
 *   mute | unmute | vin break N | vin slow MS | vin abort (the next VIN answer) |
 *   dm1 short | dm1 long | dm1 break | dm1 off | dm1 on |
 *   hours run (+0.05 h per hours_step_s of running engine) | hours fixed (engine_hours) |
 *   std on | std off (the periodic messages below)
 * Periodic standard messages, each at its period (0: not sent): LFE 65266,
 * LFC 65257, IO 65244, VDHR 65217 from the ECU address; TCO1 65132 and TD
 * 65254 from the tachograph address. Their values follow the engine speed
 * (EEC1 sent with the ECU's address) and the wheel-based speed and distance
 * (CCVS, VD sent with the source address of the bus's bus-gen) read from the
 * bus, so that the ECU of one bus ignores the traffic of another bus on the
 * same wire.
 * Stops cleanly on SIGTERM and SIGINT (the FIFO is removed).
 * Log: one line per event on stdout, "<epoch ms> <text>". */
#define _GNU_SOURCE
#include "ecu_payloads.h"
#include "emu_cli.h"
#include "emu_config.h"
#include "emu_ids.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sysexits.h>
#include <time.h>
#include <unistd.h>

#define SA (cfg.address)
#define EMU_PGN_TP_CM 60416u
#define EMU_PGN_TP_DT 60160u

/* J1939-21 and scheduling constants (not settings). */
#define TP_TIMEOUT_MS 1250u  /* T3/T4: wait for CTS, EndOfMsgAck */
#define RTS_FIRST_DT_MS 5u   /* CTS -> first data packet */
#define TP_MAX_SIZE 1785u    /* largest transport message: 255 packets x 7 bytes */
#define TP_QUEUE 4           /* sessions waiting for the running BAM or RTS/CTS one */
#define POLL_MS 5
#define HOURS_PER_BIT 0.05
#define KM_PER_BIT 0.125
#define MS_PER_HOUR 3600000.0

static emu_ecu_sim_config cfg;
static int fd = -1;
static volatile sig_atomic_t stop;

static uint64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void logf_(const char *fmt, ...)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    printf("%lld ", (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
}

/* Source address of the vehicle traffic this ECU follows (CCVS, VD): the
 * bus-gen of the same bus. */
static uint8_t vehicle_sa;

static void tx(uint32_t id, const uint8_t *d, uint8_t len)
{
    struct can_frame f;
    memset(&f, 0, sizeof f);
    f.can_id = id | CAN_EFF_FLAG;
    f.can_dlc = len;
    memcpy(f.data, d, len);
    if (write(fd, &f, sizeof f) != (ssize_t)sizeof f) logf_("tx %08X failed: %s", id, strerror(errno));
}

/* ---- message contents ---- */

/* Engine hours: engine_hours (0.05 h/bit) unless "hours run", then +1 bit per
 * hours_step_s of running engine (EEC1 speed > 0 seen on the bus). */
static uint32_t hours_fixed_raw, hours_raw;
static bool hours_run;
static uint64_t running_ms_acc, last_eec1_ms;

/* Distance: the last VD the bus itself carried (the generator sends it), so
 * that the answer agrees with the broadcast; until one is seen, our own. */
static bool vd_seen;
static uint8_t vd_last[8];
static uint32_t own_total_8th_km; /* distance_km */

static void send_hours(void)
{
    uint8_t d[8] = {(uint8_t)hours_raw, (uint8_t)(hours_raw >> 8), (uint8_t)(hours_raw >> 16),
                    (uint8_t)(hours_raw >> 24), 0xFF, 0xFF, 0xFF, 0xFF};
    tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_HOURS, EMU_ADDRESS_GLOBAL, SA), d, 8);
}

static uint32_t total_8th_km(void)
{
    if (vd_seen) return vd_last[4] | vd_last[5] << 8 | vd_last[6] << 16 | (uint32_t)vd_last[7] << 24;
    return own_total_8th_km;
}

static void send_vd(void)
{
    uint8_t d[8];
    if (vd_seen) {
        memcpy(d, vd_last, 8);
    } else {
        uint32_t t = own_total_8th_km;
        const uint8_t own[8] = {0xFF, 0xFF, 0xFF, 0xFF, (uint8_t)t, (uint8_t)(t >> 8), (uint8_t)(t >> 16), (uint8_t)(t >> 24)};
        memcpy(d, own, 8);
    }
    tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_VD, EMU_ADDRESS_GLOBAL, SA), d, 8);
}

static void send_vdhr(void)
{
    uint32_t m5 = total_8th_km() * 25; /* 0.125 km = 125 m = 25 x 5 m */
    uint8_t d[8] = {(uint8_t)m5, (uint8_t)(m5 >> 8), (uint8_t)(m5 >> 16), (uint8_t)(m5 >> 24), 0xFF, 0xFF, 0xFF, 0xFF};
    tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_VDHR, EMU_ADDRESS_GLOBAL, SA), d, 8);
}

/* ---- standard periodic messages ----
 * Values follow what the generator puts on the bus: engine speed (EEC1) and
 * wheel-based speed (CCVS) are read back from the bus. */
#define SA_TACHO (cfg.tachograph_address)
static uint16_t rpm_8;     /* EEC1 engine speed, 0.125 rpm/bit */
static uint16_t speed_256; /* CCVS wheel-based speed, 1/256 km/h/bit */
static bool std_on = true;
static double fuel_total_l; /* LFC total fuel used */
static double idle_fuel_l, idle_hours;

static void put32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* Fuel rate, L/h: idle about 2.5 L/h, rising with engine speed. */
static double fuel_rate_lph(void)
{
    double rpm = rpm_8 / 8.0;
    if (rpm < 1) return 0;
    double r = 2.5 + (rpm - 600) * 0.025;
    return r < 2.5 ? 2.5 : r;
}

static void send_lfe(void) /* 65266 */
{
    double rate = fuel_rate_lph(), kmh = speed_256 / 256.0;
    uint16_t r = (uint16_t)(rate / 0.05);                          /* 0.05 L/h/bit */
    uint16_t eco = rate > 0.1 && kmh > 1 ? (uint16_t)(kmh / rate * 512) : 0xFFFF; /* 1/512 km/L */
    uint8_t throttle = rpm_8 ? (uint8_t)((rpm_8 / 8.0 > 700 ? 30 : 0) / 0.4) : 0; /* 0.4 %/bit */
    uint8_t d[8] = {(uint8_t)r, (uint8_t)(r >> 8), (uint8_t)eco, (uint8_t)(eco >> 8), 0xFF, 0xFF, throttle, 0xFF};
    tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_LFE, EMU_ADDRESS_GLOBAL, SA), d, 8);
}

static void send_lfc(void) /* 65257: trip fuel, total fuel; 0.5 L/bit */
{
    uint8_t d[8];
    put32le(d, 0xFFFFFFFF);
    put32le(d + 4, (uint32_t)(fuel_total_l / 0.5));
    tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_LFC, EMU_ADDRESS_GLOBAL, SA), d, 8);
}

static void send_io(void) /* 65244: idle fuel 0.5 L/bit, idle hours 0.05 h/bit */
{
    uint8_t d[8];
    put32le(d, (uint32_t)(idle_fuel_l / 0.5));
    put32le(d + 4, (uint32_t)(idle_hours / 0.05));
    tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_IO, EMU_ADDRESS_GLOBAL, SA), d, 8);
}

static void send_tco1(void) /* 65132, from the tachograph */
{
    uint16_t v = speed_256;
    uint8_t moving = v > 256 ? 1 : 0; /* > 1 km/h */
    /* byte 1: driver 1 working state 3 bits (2 = driving when moving, 0 = rest)
     * byte 2: vehicle motion bits 1-2; bytes 7-8: tachograph vehicle speed */
    uint8_t d[8] = {(uint8_t)(moving ? 0x02 : 0x00), (uint8_t)(0xFC | moving), 0xFF, 0xFF, 0xFF, 0xFF, (uint8_t)v, (uint8_t)(v >> 8)};
    tx(emu_j1939_id(EMU_PRIO_CONTROL, EMU_PGN_TCO1, EMU_ADDRESS_GLOBAL, SA_TACHO), d, 8);
}

static void send_td(void) /* 65254: date and time, UTC */
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    gmtime_r(&ts.tv_sec, &tm);
    uint8_t d[8] = {(uint8_t)(tm.tm_sec * 4), (uint8_t)tm.tm_min, (uint8_t)tm.tm_hour, (uint8_t)(tm.tm_mon + 1),
                    (uint8_t)(tm.tm_mday * 4), (uint8_t)(tm.tm_year + 1900 - 1985), 125, 125};
    tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_TD, EMU_ADDRESS_GLOBAL, SA_TACHO), d, 8);
}

/* True when a message of that period (0: never) is due; sets the next time. */
static bool std_due(uint64_t now, uint32_t period_ms, uint64_t *next)
{
    if (!period_ms || now < *next) return false;
    *next = now + period_ms;
    return true;
}

/* Called every loop: integrates fuel and idle time, sends what is due. */
static void std_tick(uint64_t now)
{
    static uint64_t next_tco1, next_td, next_lfe, next_slow, last;
    if (!last) last = now;
    double dt_h = (now - last) / MS_PER_HOUR;
    last = now;
    double rate = fuel_rate_lph();
    fuel_total_l += rate * dt_h;
    if (rpm_8 && speed_256 < 256) {
        idle_fuel_l += rate * dt_h;
        idle_hours += dt_h;
    }
    if (!std_on) return;
    if (std_due(now, cfg.tco1_period_ms, &next_tco1)) send_tco1();
    if (std_due(now, cfg.td_period_ms, &next_td)) send_td();
    if (std_due(now, cfg.lfe_period_ms, &next_lfe)) send_lfe();
    if (std_due(now, cfg.slow_period_ms, &next_slow)) {
        send_lfc();
        send_io();
        send_vdhr();
    }
}
/* ---- answers built once from the settings ----
 * Each goes as one frame when it fits in 8 bytes, otherwise through the
 * transport protocol: BAM on a broadcast request, RTS/CTS on an addressed one. */
typedef struct {
    uint32_t pgn;
    uint8_t data[ECU_PAYLOAD_MAX];
    int size;
} answer_t;
enum { ANSWER_VIN, ANSWER_CI, ANSWER_SOFT, ANSWER_DM2, ANSWER_COUNT };
static answer_t answers[ANSWER_COUNT];
/* DM1 (active codes, sent by itself). DM1_SHORT: the first code in a single frame. */
static uint8_t DM1_LONG[2 + 4 * EMU_DTC_MAX];
static int dm1_long_size;
static uint8_t DM1_SHORT[8];

_Static_assert(ECU_PAYLOAD_MAX <= TP_MAX_SIZE, "an answer must fit the transport protocol");

static bool build_answer(answer_t *a, uint32_t pgn, size_t size)
{
    a->pgn = pgn;
    a->size = (int)size;
    if (!size) fprintf(stderr, "ecu-sim: the answer to PGN %u does not fit %u bytes\n", pgn, ECU_PAYLOAD_MAX);
    return size > 0;
}

static bool build_messages(void)
{
    answer_t *a = answers;
    bool ok = build_answer(&a[ANSWER_VIN], EMU_PGN_VIN, ecu_payload_vin(&cfg, a[ANSWER_VIN].data, ECU_PAYLOAD_MAX)) &&
              build_answer(&a[ANSWER_CI], EMU_PGN_CI, ecu_payload_ci(&cfg, a[ANSWER_CI].data, ECU_PAYLOAD_MAX)) &&
              build_answer(&a[ANSWER_SOFT], EMU_PGN_SOFT, ecu_payload_soft(&cfg, a[ANSWER_SOFT].data, ECU_PAYLOAD_MAX)) &&
              build_answer(&a[ANSWER_DM2], EMU_PGN_DM2, ecu_payload_dtc(&cfg.dm2, a[ANSWER_DM2].data, ECU_PAYLOAD_MAX));

    dm1_long_size = (int)ecu_payload_dtc(&cfg.dm1, DM1_LONG, sizeof DM1_LONG);
    memset(DM1_SHORT, 0xFF, sizeof DM1_SHORT);
    memcpy(DM1_SHORT, DM1_LONG, 6);

    hours_fixed_raw = hours_raw = (uint32_t)(cfg.engine_hours / HOURS_PER_BIT + 0.5);
    own_total_8th_km = (uint32_t)(cfg.distance_km / KM_PER_BIT + 0.5);
    fuel_total_l = cfg.fuel_total_l;
    idle_fuel_l = cfg.idle_fuel_l;
    idle_hours = cfg.idle_hours;
    return ok && dm1_long_size > 0;
}

/* ---- behaviour switches (FIFO) ---- */
static bool muted, dm1_on = true, dm1_long = true;
/* "vin ..." commands shape the next VIN answer only; the other answers keep
 * answer_packet_gap_ms and are never broken on purpose. */
static int vin_break_after;  /* >0: next VIN session stops after this packet */
static int vin_gap_ms;        /* gap between VIN packets; starts at answer_packet_gap_ms */
static bool vin_abort_next, dm1_break_next;

/* ---- one BAM sender ---- */
typedef struct {
    bool active;
    uint32_t pgn;
    uint8_t data[ECU_PAYLOAD_MAX];
    int size, packets, next;
    uint64_t due;
    int break_after;
    int gap;
} bam_t;
static bam_t bam;
static bam_t bam_queue[TP_QUEUE];
static int bam_queued;

static void bam_begin(uint32_t pgn, const uint8_t *d, int size, int gap, int break_after)
{
    bam_t b = {.active = true, .pgn = pgn, .size = size, .packets = (size + 6) / 7, .next = 1, .gap = gap,
               .break_after = break_after};
    memcpy(b.data, d, (size_t)size);
    if (bam.active) {
        if (bam_queued < TP_QUEUE) bam_queue[bam_queued++] = b;
        else logf_("BAM pgn %u: %d sessions waiting, dropped", pgn, bam_queued);
        return;
    }
    bam = b;
    const uint8_t cm[8] = {0x20, (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)bam.packets, 0xFF,
                           (uint8_t)pgn, (uint8_t)(pgn >> 8), (uint8_t)(pgn >> 16)};
    tx(emu_j1939_id(EMU_PRIO_TP, EMU_PGN_TP_CM, EMU_ADDRESS_GLOBAL, SA), cm, 8);
    bam.due = mono_ms() + (uint64_t)gap;
}

static void send_dt(uint32_t id, const uint8_t *data, int size, int seq)
{
    uint8_t d[8];
    memset(d, 0xFF, 8);
    d[0] = (uint8_t)seq;
    int off = (seq - 1) * 7;
    int n = size - off < 7 ? size - off : 7;
    memcpy(d + 1, data + off, (size_t)n);
    tx(id, d, 8);
}

static void bam_tick(uint64_t now)
{
    if (!bam.active || now < bam.due) return;
    send_dt(emu_j1939_id(EMU_PRIO_TP, EMU_PGN_TP_DT, EMU_ADDRESS_GLOBAL, SA), bam.data, bam.size, bam.next);
    if (bam.break_after && bam.next == bam.break_after) {
        logf_("BAM pgn %u broken after packet %d", bam.pgn, bam.next);
        bam.active = false;
    } else if (++bam.next > bam.packets) {
        bam.active = false;
    } else {
        bam.due = now + (uint64_t)bam.gap;
    }
    if (!bam.active && bam_queued) {
        bam_t b = bam_queue[0];
        memmove(bam_queue, bam_queue + 1, sizeof bam_queue[0] * (size_t)--bam_queued);
        bam_begin(b.pgn, b.data, b.size, b.gap, b.break_after);
    }
}

/* ---- one RTS/CTS sender at a time; further sessions wait in a queue ---- */
typedef struct {
    enum { RTS_IDLE, RTS_WAIT_CTS, RTS_SENDING, RTS_WAIT_EOMA } st;
    uint8_t da;
    uint32_t pgn;
    uint8_t data[ECU_PAYLOAD_MAX];
    int size, packets, next, last_allowed;
    uint64_t due, deadline;
    int break_after;
    bool abort_after_first;
    int gap;
} rts_t;
static rts_t rts;
static rts_t rts_queue[TP_QUEUE];
static int rts_queued;

static void rts_send_rts(void)
{
    const uint8_t cm[8] = {0x10, (uint8_t)rts.size, (uint8_t)(rts.size >> 8), (uint8_t)rts.packets, 0xFF,
                           (uint8_t)rts.pgn, (uint8_t)(rts.pgn >> 8), (uint8_t)(rts.pgn >> 16)};
    tx(emu_j1939_id(EMU_PRIO_TP, EMU_PGN_TP_CM, rts.da, SA), cm, 8);
    rts.deadline = mono_ms() + TP_TIMEOUT_MS; /* T3: wait for CTS */
}

static void rts_begin(uint8_t da, const answer_t *a, int gap, int break_after, bool abort_after_first)
{
    rts_t r = {.st = RTS_WAIT_CTS, .da = da, .pgn = a->pgn, .size = a->size, .packets = (a->size + 6) / 7,
               .gap = gap, .break_after = break_after, .abort_after_first = abort_after_first};
    memcpy(r.data, a->data, (size_t)a->size);
    if (rts.st != RTS_IDLE) {
        if (rts_queued < TP_QUEUE) {
            rts_queue[rts_queued++] = r;
            logf_("RTS/CTS pgn %u to 0x%02X waits for the running session", a->pgn, da);
        } else {
            logf_("RTS/CTS pgn %u to 0x%02X: %d sessions waiting, ignored", a->pgn, da, rts_queued);
        }
        return;
    }
    rts = r;
    rts_send_rts();
}

/* The session is over: the next waiting one starts. */
static void rts_end(void)
{
    rts.st = RTS_IDLE;
    if (!rts_queued) return;
    rts = rts_queue[0];
    memmove(rts_queue, rts_queue + 1, sizeof rts_queue[0] * (size_t)--rts_queued);
    rts_send_rts();
}

static void rts_abort(uint8_t reason, const char *why)
{
    const uint8_t cm[8] = {0xFF, reason, 0xFF, 0xFF, 0xFF,
                           (uint8_t)rts.pgn, (uint8_t)(rts.pgn >> 8), (uint8_t)(rts.pgn >> 16)};
    tx(emu_j1939_id(EMU_PRIO_TP, EMU_PGN_TP_CM, rts.da, SA), cm, 8);
    logf_("RTS/CTS pgn %u to 0x%02X aborted: %s", rts.pgn, rts.da, why);
    rts_end();
}

static void rts_tick(uint64_t now)
{
    if (rts.st == RTS_SENDING && now >= rts.due) {
        send_dt(emu_j1939_id(EMU_PRIO_TP, EMU_PGN_TP_DT, rts.da, SA), rts.data, rts.size, rts.next);
        if (rts.abort_after_first) {
            rts_abort(0x03, "vin abort");
            return;
        }
        if (rts.break_after && rts.next == rts.break_after) {
            logf_("RTS/CTS pgn %u to 0x%02X broken after packet %d", rts.pgn, rts.da, rts.next);
            rts_end();
            return;
        }
        if (rts.next == rts.packets) {
            rts.st = RTS_WAIT_EOMA;
            rts.deadline = now + TP_TIMEOUT_MS;
        } else if (rts.next == rts.last_allowed) {
            rts.st = RTS_WAIT_CTS;
            rts.deadline = now + TP_TIMEOUT_MS;
        }
        rts.next++;
        rts.due = now + (uint64_t)rts.gap;
    } else if ((rts.st == RTS_WAIT_CTS || rts.st == RTS_WAIT_EOMA) && now >= rts.deadline) {
        logf_("RTS/CTS pgn %u to 0x%02X: no %s, dropped", rts.pgn, rts.da,
              rts.st == RTS_WAIT_CTS ? "CTS" : "EndOfMsgAck");
        rts_end();
    }
}

static void on_cm_to_us(uint8_t from, const uint8_t *d)
{
    uint32_t pgn = d[5] | d[6] << 8 | (uint32_t)d[7] << 16;
    if (rts.st == RTS_IDLE || pgn != rts.pgn || from != rts.da) return;
    if (d[0] == 0x11 && rts.st == RTS_WAIT_CTS) { /* CTS */
        if (d[1] == 0) {                            /* hold */
            rts.deadline = mono_ms() + TP_TIMEOUT_MS;
            return;
        }
        rts.next = d[2];
        rts.last_allowed = d[2] + d[1] - 1;
        rts.st = RTS_SENDING;
        rts.due = mono_ms() + RTS_FIRST_DT_MS;
    } else if (d[0] == 0x13 && rts.st == RTS_WAIT_EOMA) {
        logf_("pgn %u to 0x%02X by RTS/CTS acknowledged", pgn, from);
        rts_end();
    } else if (d[0] == 0xFF) {
        logf_("RTS/CTS pgn %u aborted by 0x%02X (reason %u)", pgn, from, d[1]);
        rts_end();
    }
}

static void answer(const answer_t *a, uint8_t from, bool global)
{
    if (a->size <= 8) {
        uint8_t d[8];
        memset(d, 0xFF, sizeof d);
        memcpy(d, a->data, (size_t)a->size);
        tx(emu_j1939_id(EMU_PRIO_DEFAULT, a->pgn, EMU_ADDRESS_GLOBAL, SA), d, 8);
        return;
    }
    bool vin = a->pgn == EMU_PGN_VIN;
    int gap = vin ? vin_gap_ms : (int)cfg.answer_packet_gap_ms;
    int break_after = vin ? vin_break_after : 0;
    if (vin) vin_break_after = 0;
    if (global) {
        bam_begin(a->pgn, a->data, a->size, gap, break_after);
    } else {
        rts_begin(from, a, gap, break_after, vin && vin_abort_next);
        if (vin) vin_abort_next = false;
    }
}

static void on_request(uint8_t from, uint8_t da, const uint8_t *d)
{
    uint32_t pgn = d[0] | d[1] << 8 | (uint32_t)d[2] << 16;
    bool global = da == EMU_ADDRESS_GLOBAL;
    if (muted) {
        logf_("request %u from 0x%02X%s: muted", pgn, from, global ? " (broadcast)" : "");
        return;
    }
    logf_("request %u from 0x%02X%s", pgn, from, global ? " (broadcast)" : "");
    if (pgn == EMU_PGN_HOURS) {
        send_hours();
        return;
    }
    if (pgn == EMU_PGN_VD) {
        send_vd();
        return;
    }
    if (pgn == EMU_PGN_VDHR) {
        send_vdhr();
        return;
    }
    for (int i = 0; i < ANSWER_COUNT; i++) {
        if (answers[i].pgn == pgn) {
            answer(&answers[i], from, global);
            return;
        }
    }
    if (!global) {
        const uint8_t nack[8] = {0x01, 0xFF, 0xFF, 0xFF, from, d[0], d[1], d[2]};
        tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_ACK, EMU_ADDRESS_GLOBAL, SA), nack, 8);
    }
}

static void on_ctl(char *line)
{
    int n;
    logf_("ctl: %s", line);
    if (!strcmp(line, "mute")) muted = true;
    else if (!strcmp(line, "unmute")) muted = false;
    else if (sscanf(line, "vin break %d", &n) == 1) vin_break_after = n;
    else if (sscanf(line, "vin slow %d", &n) == 1) vin_gap_ms = n;
    else if (!strcmp(line, "vin abort")) vin_abort_next = true;
    else if (!strcmp(line, "dm1 short")) dm1_long = false;
    else if (!strcmp(line, "dm1 long")) dm1_long = true;
    else if (!strcmp(line, "dm1 break")) dm1_break_next = true;
    else if (!strcmp(line, "dm1 off")) dm1_on = false;
    else if (!strcmp(line, "dm1 on")) dm1_on = true;
    else if (!strcmp(line, "std on")) std_on = true;
    else if (!strcmp(line, "std off")) std_on = false;
    else if (!strcmp(line, "hours run")) hours_run = true;
    else if (!strcmp(line, "hours fixed")) {
        hours_run = false;
        hours_raw = hours_fixed_raw;
    }
    else logf_("ctl: unknown command");
}

/* DM1 once per dm1_period_ms while "dm1 on". */
static void dm1_tick(uint64_t now, uint64_t *next_dm1)
{
    if (now < *next_dm1) return;
    if (!dm1_on) {
        *next_dm1 = now + cfg.dm1_period_ms;
        return;
    }
    *next_dm1 += cfg.dm1_period_ms;
    if (dm1_long && dm1_long_size > 8) {
        bam_begin(EMU_PGN_DM1, DM1_LONG, dm1_long_size, (int)cfg.dm1_packet_gap_ms, dm1_break_next ? 1 : 0);
        dm1_break_next = false;
    } else {
        tx(emu_j1939_id(EMU_PRIO_DEFAULT, EMU_PGN_DM1, EMU_ADDRESS_GLOBAL, SA), DM1_SHORT, 8);
    }
}

static void on_signal(int s) { (void)s; stop = 1; }

int main(int argc, char **argv)
{
    emu_cli cli;
    emu_bus_config bus;
    int rc = emu_cli_setup("ecu-sim", argc, argv, &cli, &bus);
    if (rc != EMU_CLI_RUN) return rc;
    cfg = bus.ecu_sim;
    vehicle_sa = bus.bus_gen.source_address;
    const char *ifname = cli.interface, *ctl = cli.control_fifo;
    vin_gap_ms = (int)cfg.answer_packet_gap_ms;
    if (!build_messages()) return EX_CONFIG;
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    fd = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", ifname);
    if (fd < 0 || ioctl(fd, SIOCGIFINDEX, &ifr) < 0) {
        perror(ifname);
        return 1;
    }
    struct sockaddr_can addr = {.can_family = AF_CAN, .can_ifindex = ifr.ifr_ifindex};
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        perror("bind");
        return 1;
    }

    unlink(ctl);
    if (mkfifo(ctl, 0660) < 0) {
        perror(ctl);
        return 1;
    }
    int cfd = open(ctl, O_RDWR | O_NONBLOCK);
    if (cfd < 0) {
        perror(ctl);
        unlink(ctl);
        return 1;
    }
    logf_("ecu-sim: bus %s on %s, address 0x%02X, control %s", bus.name, ifname, SA, ctl);

    char cbuf[256];
    size_t clen = 0;
    uint64_t next_dm1 = mono_ms() + cfg.dm1_period_ms;
    while (!stop) {
        struct pollfd p[2] = {{.fd = fd, .events = POLLIN}, {.fd = cfd, .events = POLLIN}};
        poll(p, 2, POLL_MS);
        uint64_t now = mono_ms();
        if (p[0].revents & POLLIN) {
            struct can_frame f;
            if (read(fd, &f, sizeof f) == (ssize_t)sizeof f && (f.can_id & CAN_EFF_FLAG) &&
                !(f.can_id & CAN_ERR_FLAG)) {
                uint32_t id = f.can_id & CAN_EFF_MASK;
                uint32_t pf = (id >> 16) & 0xFF;
                uint8_t da = pf < EMU_PDU2_FIRST ? (uint8_t)(id >> 8) : EMU_ADDRESS_GLOBAL, from = (uint8_t)id;
                uint32_t pgn = pf < EMU_PDU2_FIRST ? ((id >> 8) & 0x3FF00) : ((id >> 8) & 0x3FFFF);
                /* The generator may transmit with our address (EEC1 of this
                 * engine); our own frames never come back on this socket (no
                 * CAN_RAW_RECV_OWN_MSGS). */
                if (pgn == EMU_PGN_VD && from == vehicle_sa && f.can_dlc == 8) {
                    memcpy(vd_last, f.data, 8);
                    vd_seen = true;
                } else if (pgn == EMU_PGN_CCVS && from == vehicle_sa && f.can_dlc >= 3) {
                    uint16_t raw = (uint16_t)(f.data[1] | f.data[2] << 8);
                    if (raw < 0xFE00) speed_256 = raw;
                } else if (pgn == EMU_PGN_EEC1 && from == SA && f.can_dlc >= 5) {
                    /* engine running: speed bytes 4-5 neither 0 nor "not available" */
                    uint16_t raw = (uint16_t)(f.data[3] | f.data[4] << 8);
                    rpm_8 = raw < 0xFE00 ? raw : 0;
                    if (hours_run && raw != 0 && raw < 0xFE00 && last_eec1_ms) {
                        running_ms_acc += now - last_eec1_ms < 1000 ? now - last_eec1_ms : 0;
                        if (running_ms_acc >= (uint64_t)cfg.hours_step_s * 1000) {
                            running_ms_acc -= (uint64_t)cfg.hours_step_s * 1000;
                            hours_raw++;
                        }
                    }
                    last_eec1_ms = now;
                }
                if (from != SA) {
                    if (pgn == EMU_PGN_REQUEST && f.can_dlc >= 3 && (da == SA || da == EMU_ADDRESS_GLOBAL))
                        on_request(from, da, f.data);
                    else if (pgn == EMU_PGN_TP_CM && f.can_dlc == 8 && da == SA)
                        on_cm_to_us(from, f.data);
                }
            }
        }
        if (p[1].revents & POLLIN) {
            char c;
            while (read(cfd, &c, 1) == 1) {
                if (c == '\n') {
                    cbuf[clen] = 0;
                    if (clen) on_ctl(cbuf);
                    clen = 0;
                } else if (clen + 1 < sizeof cbuf) {
                    cbuf[clen++] = c;
                }
            }
        }
        if (cfg.dm1_period_ms) dm1_tick(now, &next_dm1); /* 0: no DM1 broadcast */
        std_tick(now);
        bam_tick(now);
        rts_tick(now);
    }
    unlink(ctl);
    logf_("ecu-sim stopped");
    return 0;
}
