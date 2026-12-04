/* Settings of the bus emulator (bus-gen and ecu-sim), read from one YAML
 * scenario file (config/emulator.yaml): a list of buses, each with the
 * settings of its bus-gen and its ecu-sim. Both programs read and check the
 * whole file, then run the bus named on their command line. The rules of
 * acceptance are those of the logger's settings (libs/config,
 * yaml_reader.hpp).
 *
 * A period of 0 ms means "not sent" wherever the settings say so. */
#ifndef EMU_CONFIG_H
#define EMU_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EMU_NAME_MAX 32u      /* name of a bus or of a static message */
#define EMU_BUSES_MAX 8u      /* buses of one scenario file */
#define EMU_MESSAGES_MAX 32u  /* static messages of one bus-gen */
#define EMU_VIN_MAX 64u       /* characters; the '*' terminator is added by ecu-sim */
#define EMU_FIELD_MAX 64u     /* one text field of CI or SOFT, without its '*' */
#define EMU_SOFT_IDS_MAX 4u   /* software identification fields */
#define EMU_DTC_MAX 8u        /* codes of one DM1 or DM2 */
#define EMU_FRAME_BYTES 8u    /* data of a static message: one classic CAN frame */

/* A frame bus-gen sends unchanged every period_ms. */
typedef struct {
    char name[EMU_NAME_MAX + 1];
    uint32_t id;                   /* 29-bit identifier */
    uint32_t period_ms;            /* multiple of tick_ms, never 0 */
    uint8_t data[EMU_FRAME_BYTES];
} emu_message;

typedef struct {
    uint8_t source_address;
    uint32_t tick_ms;              /* scheduler step; every period is a multiple of it */
    uint32_t eec1_period_ms;       /* the four periods: 0 = not sent */
    uint32_t ccvs_period_ms;
    uint32_t vd_period_ms;
    uint32_t sequence_period_ms;
    uint32_t sequence_frame_id;    /* test frame with a running counter */
    uint32_t marker_frame_id;      /* one frame per FIFO command */
    double engine_rpm;             /* running engine */
    double speed_kmh;
    uint32_t ramp_ms;              /* 0 -> running and back */
    double odometer_km;            /* at start */
    uint32_t silence_delay_ms;     /* "engine off" without an argument */
    emu_message messages[EMU_MESSAGES_MAX];
    uint8_t message_count;
} emu_bus_gen_config;

typedef struct {
    uint32_t spn;
    uint8_t fmi;
    uint8_t count;
} emu_dtc;

/* A diagnostic message of the DM1 layout (DM1, DM2): lamps, then the codes. */
typedef struct {
    uint8_t lamp_status;
    uint8_t lamp_flash;
    emu_dtc codes[EMU_DTC_MAX];
    uint8_t code_count;
} emu_dtc_list;

/* Component identification (CI, PGN 65259): four ASCII fields. */
typedef struct {
    char make[EMU_FIELD_MAX + 1];
    char model[EMU_FIELD_MAX + 1];
    char serial_number[EMU_FIELD_MAX + 1];
    char unit_number[EMU_FIELD_MAX + 1];
} emu_component_id;

typedef struct {
    uint8_t address;
    uint8_t tachograph_address;
    double engine_hours;
    uint32_t hours_step_s;         /* "hours run": one 0.05 h step per this much running */
    char vin[EMU_VIN_MAX + 1];
    uint32_t answer_packet_gap_ms; /* transport answers to requests (VIN, CI, SOFT, DM2) */
    double distance_km;            /* answered until a VD frame is seen on the bus */
    emu_component_id component_id;
    char software_ids[EMU_SOFT_IDS_MAX][EMU_FIELD_MAX + 1];
    uint8_t software_id_count;
    uint32_t dm1_period_ms;        /* 0 = no DM1 broadcast */
    uint32_t dm1_packet_gap_ms;
    emu_dtc_list dm1;              /* active codes, sent once per dm1_period_ms */
    emu_dtc_list dm2;              /* previously active codes, on request */
    double fuel_total_l;
    double idle_fuel_l;
    double idle_hours;
    uint32_t tco1_period_ms;       /* the periods: 0 = not sent */
    uint32_t td_period_ms;
    uint32_t lfe_period_ms;
    uint32_t slow_period_ms;       /* LFC, IO, VDHR */
} emu_ecu_sim_config;

/* One bus of the scenario: what its bus-gen and its ecu-sim do. */
typedef struct {
    char name[EMU_NAME_MAX + 1];
    emu_bus_gen_config bus_gen;
    emu_ecu_sim_config ecu_sim;
} emu_bus_config;

typedef struct {
    emu_bus_config buses[EMU_BUSES_MAX];
    uint8_t bus_count;
} emu_config;

/* Reads and checks the whole file. Returns 0, or -1 with the reason in err
 * (always NUL-terminated). */
int emu_config_load(const char *file, emu_config *out, char *err, size_t err_len);

/* The bus of that name, or NULL. */
const emu_bus_config *emu_config_bus(const emu_config *config, const char *name);

/* Identifiers (29 bits) that the bus-gen and the ecu-sim of one bus send on
 * their own: the periodic messages that are switched on, the DM1 broadcast,
 * the static messages and the marker frame (not the answers to requests).
 * Writes at most `cap` and returns how many there are. */
size_t emu_bus_sent_ids(const emu_bus_config *bus, uint32_t *out, size_t cap);

/* Upper bound of emu_bus_sent_ids for any bus. */
#define EMU_SENT_IDS_MAX (EMU_MESSAGES_MAX + 16u)

#ifdef __cplusplus
}
#endif
#endif
