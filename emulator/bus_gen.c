/* bus-gen: J1939 vehicle traffic generator, one per bus of a scenario
 * (emulator/README.md):
 *
 *   bus-gen --config FILE --bus NAME --interface IF --control-fifo PATH
 *   bus-gen --config FILE --check-config
 *
 * Settings: the bus_gen section of bus NAME in FILE (config/emulator.yaml).
 * Sends from source_address, each at its period (0 = not sent): EEC1 61444
 * (engine speed), CCVS 65265 (wheel-based speed), VD 65248 (distance,
 * integrated from the speed), a test frame with a running 32-bit counter in
 * bytes 1-4 (receivers count lost frames from it; "seq off" stops it), and
 * the static messages of the settings, unchanged.
 * FIFO commands, one per line, each logged with its time:
 *   engine off [DELAY_MS]  rpm ramps to 0; the bus goes silent DELAY_MS later
 *                          (default: engine.silence_delay_ms; -1: bus stays up)
 *   engine on              bus back, rpm ramps up
 *   bus cut | bus restore  all frames stop at once / resume
 *   drop ID | undrop ID    stop / resume one identifier (hex)
 *   seq on | seq off
 * Every command is preceded on the bus by a marker frame (even while the bus
 * is "cut"), so the receiver can time the command itself.
 * Stops cleanly on SIGTERM and SIGINT (the FIFO is removed).
 * Log: "<epoch ms> <text>" on stdout. */
#define _GNU_SOURCE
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
#include <time.h>
#include <unistd.h>

#define MS_PER_HOUR 3600000.0

static emu_bus_gen_config cfg;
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

static bool bus_on = true, seq_on = true;
static uint32_t dropped[8];
static int ndropped;
static unsigned long long tx_fail;

static void tx(uint32_t id, const uint8_t *d)
{
    if (!bus_on) return;
    for (int i = 0; i < ndropped; i++)
        if (dropped[i] == id) return;
    struct can_frame f;
    memset(&f, 0, sizeof f);
    f.can_id = id | CAN_EFF_FLAG;
    f.can_dlc = 8;
    memcpy(f.data, d, 8);
    if (write(fd, &f, sizeof f) != (ssize_t)sizeof f) tx_fail++;
}

/* Identifier of a broadcast PGN from the configured address. */
static uint32_t own_id(unsigned prio, uint32_t pgn)
{
    return emu_j1939_id(prio, pgn, EMU_ADDRESS_GLOBAL, cfg.source_address);
}

/* Schedule steps of a period; 0: the message is not sent. */
static uint64_t ticks_of(uint32_t period_ms)
{
    return period_ms / cfg.tick_ms;
}

static bool is_due(uint64_t tick, uint64_t ticks)
{
    return ticks && tick % ticks == 0;
}

/* engine model: target rpm, linear ramp; set from the settings in main() */
static double rpm, rpm_target, kmh, kmh_target, km;
static uint64_t silence_at; /* 0: none; time at which the bus goes silent */

/* A marker frame for every command, sent whatever the bus state: the device
 * under test timestamps it with its own clock, so command times need no
 * clock comparison between machines. Data: running command number. */
static void marker(void)
{
    static uint32_t n;
    struct can_frame f;
    memset(&f, 0, sizeof f);
    f.can_id = cfg.marker_frame_id | CAN_EFF_FLAG;
    f.can_dlc = 8;
    n++;
    memcpy(f.data, &n, 4);
    if (write(fd, &f, sizeof f) != (ssize_t)sizeof f) tx_fail++;
}

static void on_ctl(char *line)
{
    long n;
    unsigned id;
    logf_("ctl: %s", line);
    marker();
    if (!strncmp(line, "engine off", 10)) {
        n = (long)cfg.silence_delay_ms;
        sscanf(line + 10, "%ld", &n);
        rpm_target = 0;
        kmh_target = 0;
        silence_at = n < 0 ? 0 : mono_ms() + cfg.ramp_ms + (uint64_t)n;
    } else if (!strcmp(line, "engine on")) {
        silence_at = 0;
        bus_on = true;
        rpm_target = cfg.engine_rpm;
        kmh_target = cfg.speed_kmh;
    } else if (!strcmp(line, "bus cut")) bus_on = false;
    else if (!strcmp(line, "bus restore")) bus_on = true;
    else if (sscanf(line, "drop %x", &id) == 1) {
        if (ndropped < 8) dropped[ndropped++] = id;
    } else if (sscanf(line, "undrop %x", &id) == 1) {
        for (int i = 0; i < ndropped; i++)
            if (dropped[i] == id) dropped[i--] = dropped[--ndropped];
    } else if (!strcmp(line, "seq on")) seq_on = true;
    else if (!strcmp(line, "seq off")) seq_on = false;
    else logf_("ctl: unknown command");
}

static void on_signal(int s)
{
    (void)s;
    stop = 1;
}

int main(int argc, char **argv)
{
    emu_cli cli;
    emu_bus_config bus;
    int rc = emu_cli_setup("bus-gen", argc, argv, &cli, &bus);
    if (rc != EMU_CLI_RUN) return rc;
    cfg = bus.bus_gen;
    const char *ifname = cli.interface, *ctl = cli.control_fifo;
    rpm = rpm_target = cfg.engine_rpm;
    kmh = kmh_target = cfg.speed_kmh;
    km = cfg.odometer_km;
    const uint64_t eec1_ticks = ticks_of(cfg.eec1_period_ms), ccvs_ticks = ticks_of(cfg.ccvs_period_ms),
                   vd_ticks = ticks_of(cfg.vd_period_ms), seq_ticks = ticks_of(cfg.sequence_period_ms);
    const double ramp_ticks = (double)ticks_of(cfg.ramp_ms);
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
    setsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, NULL, 0); /* transmit only */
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
    logf_("bus-gen: bus %s on %s, control %s", bus.name, ifname, ctl);

    char cbuf[128];
    size_t clen = 0;
    uint64_t t0 = mono_ms(), tick = 0;
    uint32_t seq = 0;
    while (!stop) {
        /* ticks on an absolute schedule */
        uint64_t due = t0 + (tick + 1) * cfg.tick_ms, now = mono_ms();
        struct pollfd p = {.fd = cfd, .events = POLLIN};
        poll(&p, 1, due > now ? (int)(due - now) : 0);
        if (p.revents & POLLIN) {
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
        now = mono_ms();
        if (now < due) continue;
        tick++;
        if (silence_at && now >= silence_at) {
            silence_at = 0;
            bus_on = false;
            logf_("bus silent (ignition off)");
        }
        /* ramps: full range in ramp_ms */
        double step = cfg.engine_rpm / ramp_ticks, vstep = cfg.speed_kmh / ramp_ticks;
        rpm += rpm < rpm_target ? (rpm_target - rpm < step ? rpm_target - rpm : step)
                                : (rpm - rpm_target < step ? rpm_target - rpm : -step);
        kmh += kmh < kmh_target ? (kmh_target - kmh < vstep ? kmh_target - kmh : vstep)
                                : (kmh - kmh_target < vstep ? kmh_target - kmh : -vstep);
        km += kmh * cfg.tick_ms / MS_PER_HOUR;

        if (seq_on && is_due(tick, seq_ticks)) {
            uint8_t d[8] = {(uint8_t)seq, (uint8_t)(seq >> 8), (uint8_t)(seq >> 16), (uint8_t)(seq >> 24), 0xFF, 0xFF, 0xFF, 0xFF};
            tx(cfg.sequence_frame_id, d);
            if (bus_on) seq++;
        }
        if (is_due(tick, eec1_ticks)) {
            uint16_t r = (uint16_t)(rpm * 8);
            uint8_t d[8] = {0xFF, 0xFF, 0xFF, (uint8_t)r, (uint8_t)(r >> 8), 0xFF, 0xFF, 0xFF};
            tx(own_id(EMU_PRIO_CONTROL, EMU_PGN_EEC1), d);
        }
        if (is_due(tick, ccvs_ticks)) {
            uint16_t v = (uint16_t)(kmh * 256);
            uint8_t d[8] = {0xFF, (uint8_t)v, (uint8_t)(v >> 8), 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
            tx(own_id(EMU_PRIO_DEFAULT, EMU_PGN_CCVS), d);
        }
        if (is_due(tick, vd_ticks)) {
            uint32_t t = (uint32_t)(km * 8);
            uint8_t d[8] = {0xFF, 0xFF, 0xFF, 0xFF, (uint8_t)t, (uint8_t)(t >> 8), (uint8_t)(t >> 16), (uint8_t)(t >> 24)};
            tx(own_id(EMU_PRIO_DEFAULT, EMU_PGN_VD), d);
        }
        for (unsigned i = 0; i < cfg.message_count; i++) {
            const emu_message *m = &cfg.messages[i];
            if (is_due(tick, ticks_of(m->period_ms))) tx(m->id, m->data);
        }
    }
    unlink(ctl);
    logf_("bus-gen stopped, %llu failed writes", tx_fail);
    return 0;
}
