/* The OBD-II engine ECU of ecu-sim in J1962 mode (mode: j1962): a car or van
 * behind its gateway. Nothing is broadcast; the ECU only answers requests,
 * ISO 15765-4 on 11-bit identifiers: functional requests on obd.functional_id
 * (0x7DF), physical ones on obd.request_id (0x7E0), answers and flow control
 * expected from the tester on request_id, answers from obd.response_id (0x7E8).
 *
 * Values follow the drive cycle of bus_gen.engine (engine_model.c), from
 * obd.odometer_km; coolant warms up while the engine runs, fuel is used by
 * the engine speed. Codes come from obd.stored_dtcs / pending_dtcs.
 *
 * Control FIFO (ecu_sim.control_fifo), one command per line, each logged:
 *   mute | unmute                      no answers / answers again
 *   engine off [DELAY_MS] | engine on  as for bus-gen (which forwards these
 *                                      here in J1962 mode); DELAY_MS after the
 *                                      ramp the ignition goes off: no answers
 *   dtc restore                        the configured codes back after a clear */
#define _GNU_SOURCE
#include "obd_ecu.h"

#include "emu_io.h"
#include "engine_model.h"
#include "isotp.h"
#include "obd.h"

#include <linux/can.h>
#include <linux/can/raw.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define POLL_MS 5
#define PCI_TYPE 0xF0u
#define PCI_SF 0x00u
#define PCI_FC 0x30u
#define SERVICE_CLEAR 0x04u
#define MS_PER_S 1000.0
#define MS_PER_HOUR 3600000.0
#define RPM_PER_UNIT 1000.0 /* obd.fuel.lph_per_1000rpm */

static const emu_config *all;
static const emu_obd_config *obd;
static int fd = -1;
static volatile sig_atomic_t stop;

static emu_engine engine;
static bool muted, ignition = true, codes_cleared;
static uint64_t ignition_off_at; /* 0: none */
static double run_s, coolant_c, fuel_used_l;
static isotp_tx tp;

static void on_signal(int s)
{
    (void)s;
    stop = 1;
}

static void send_frame(uint32_t id, const uint8_t data[8], void *ctx)
{
    (void)ctx;
    struct can_frame f;
    memset(&f, 0, sizeof f);
    f.can_id = id; /* 11-bit */
    f.can_dlc = 8;
    memcpy(f.data, data, 8);
    if (write(fd, &f, sizeof f) != (ssize_t)sizeof f) emu_log("tx %03X failed", id);
}

static void state(obd_state *s)
{
    *s = (obd_state){
        .rpm = engine.rpm,
        .kmh = engine.kmh,
        .odometer_km = engine.km,
        .coolant_c = coolant_c,
        .fuel_level_pct = obd->fuel_level_pct - fuel_used_l / obd->fuel_tank_l * 100,
        .fuel_rate_lph = engine.rpm / RPM_PER_UNIT * obd->fuel_lph_per_1000rpm,
        .run_s = run_s,
        .mil = obd->mil && !codes_cleared,
        .readiness = obd->readiness,
        .stored = obd->stored_dtcs,
        .stored_count = codes_cleared ? 0 : obd->stored_dtc_count,
        .pending = obd->pending_dtcs,
        .pending_count = codes_cleared ? 0 : obd->pending_dtc_count,
        .vin = all->ecu_sim.vin,
    };
}

static void model_step(uint64_t now)
{
    static uint64_t last;
    double dt = last ? (double)(now - last) : 0;
    last = now;
    bool was_running = engine.rpm > 0;
    emu_engine_step(&engine, &all->bus_gen, dt);
    if (engine.rpm > 0) {
        if (!was_running) run_s = 0; /* a new start */
        run_s += dt / MS_PER_S;
        double rise = (obd->coolant_running_c - obd->coolant_start_c) / obd->coolant_warmup_s * dt / MS_PER_S;
        coolant_c = coolant_c + rise < obd->coolant_running_c ? coolant_c + rise : obd->coolant_running_c;
        fuel_used_l += engine.rpm / RPM_PER_UNIT * obd->fuel_lph_per_1000rpm * dt / MS_PER_HOUR;
    }
    if (ignition_off_at && now >= ignition_off_at) {
        ignition_off_at = 0;
        ignition = false;
        emu_log("ignition off: no answers");
    }
}

static void log_bytes(const char *what, uint32_t id, const uint8_t *d, size_t n)
{
    char text[3 * OBD_ANSWER_MAX + 1] = "";
    for (size_t i = 0; i < n && i < OBD_ANSWER_MAX; i++) snprintf(text + 3 * i, 4, " %02X", d[i]);
    emu_log("%s %03X:%s", what, id, text);
}

static void on_request(uint32_t id, const uint8_t *d, size_t len, uint64_t now)
{
    log_bytes(id == obd->functional_id ? "request (functional)" : "request", id, d, len);
    if (muted || !ignition) {
        emu_log("%s: no answer", muted ? "muted" : "ignition off");
        return;
    }
    obd_state s;
    state(&s);
    uint8_t out[OBD_ANSWER_MAX];
    size_t n = obd_answer(&s, d, len, out, sizeof out);
    if (!n) {
        emu_log("not supported: no answer");
        return;
    }
    if (d[0] == SERVICE_CLEAR) {
        if (obd->dtcs_clearable) codes_cleared = true;
        emu_log("codes %s", obd->dtcs_clearable ? "cleared" : "kept (obd.dtcs_clearable: false)");
    }
    if (tp.st != ISOTP_IDLE) emu_log("the unfinished answer is dropped");
    log_bytes("answer", obd->response_id, out, n);
    isotp_start(&tp, obd->response_id, out, n, obd->padding, now, send_frame, NULL);
}

static void on_ctl(char *line)
{
    long n;
    emu_log("ctl: %s", line);
    if (!strcmp(line, "mute")) muted = true;
    else if (!strcmp(line, "unmute")) muted = false;
    else if (!strncmp(line, "engine off", 10)) {
        n = (long)all->bus_gen.silence_delay_ms;
        sscanf(line + 10, "%ld", &n);
        emu_engine_run(&engine, &all->bus_gen, false);
        ignition_off_at = n < 0 ? 0 : emu_mono_ms() + all->bus_gen.ramp_ms + (uint64_t)n;
    } else if (!strcmp(line, "engine on")) {
        ignition_off_at = 0;
        ignition = true;
        emu_engine_run(&engine, &all->bus_gen, true);
    } else if (!strcmp(line, "dtc restore")) codes_cleared = false;
    else emu_log("ctl: unknown command");
}

int obd_ecu_run(const emu_config *config)
{
    all = config;
    obd = &config->obd;
    emu_engine_init(&engine, &all->bus_gen, obd->odometer_km);
    coolant_c = obd->coolant_start_c;
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    fd = emu_can_open(all->ecu_sim.interface);
    if (fd < 0) return 1;
    const struct can_filter only[2] = {{.can_id = obd->functional_id, .can_mask = CAN_SFF_MASK | CAN_EFF_FLAG},
                                       {.can_id = obd->request_id, .can_mask = CAN_SFF_MASK | CAN_EFF_FLAG}};
    setsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, only, sizeof only);
    int cfd = emu_fifo_open(all->ecu_sim.control_fifo);
    if (cfd < 0) return 1;
    emu_log("ecu-sim J1962 (OBD-II) on %s: requests %03X/%03X, answers %03X, control %s", all->ecu_sim.interface,
            obd->functional_id, obd->request_id, obd->response_id, all->ecu_sim.control_fifo);

    emu_line_buf ctl = {.len = 0};
    while (!stop) {
        struct pollfd p[2] = {{.fd = fd, .events = POLLIN}, {.fd = cfd, .events = POLLIN}};
        uint64_t now = emu_mono_ms();
        int wait = POLL_MS;
        if (tp.st == ISOTP_SENDING) wait = tp.due > now ? (int)(tp.due - now < POLL_MS ? tp.due - now : POLL_MS) : 0;
        poll(p, 2, wait);
        now = emu_mono_ms();
        model_step(now);
        if (p[0].revents & POLLIN) {
            struct can_frame f;
            if (read(fd, &f, sizeof f) == (ssize_t)sizeof f && !(f.can_id & (CAN_EFF_FLAG | CAN_RTR_FLAG | CAN_ERR_FLAG)) &&
                f.can_dlc >= 1) {
                uint32_t id = f.can_id & CAN_SFF_MASK;
                uint8_t pci = f.data[0] & PCI_TYPE;
                size_t len = f.data[0] & 0x0F;
                if (pci == PCI_SF && len >= 1 && len < f.can_dlc)
                    on_request(id, f.data + 1, len, now);
                else if (pci == PCI_FC && id == obd->request_id)
                    isotp_on_flow_control(&tp, f.data, f.can_dlc, now);
            }
        }
        if (p[1].revents & POLLIN) emu_fifo_read(cfd, &ctl, on_ctl);
        isotp_tick(&tp, now);
    }
    unlink(all->ecu_sim.control_fifo);
    emu_log("ecu-sim stopped");
    return 0;
}
