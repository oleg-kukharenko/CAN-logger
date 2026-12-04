/* Answers of an OBD-II engine ECU (SAE J1979 / ISO 15031-5) to the request
 * data of one ISO-TP message: services 01 (current data), 03 (stored codes),
 * 04 (clear codes: positive answer; whether the codes go is up to the caller),
 * 07 (pending codes) and 09 (vehicle information). Pure functions, so that
 * the bytes can be checked by unit tests.
 *
 * Unsupported services and PIDs get no answer, as real ECUs do for the
 * functional (broadcast) requests a scan tool sends. */
#ifndef OBD_H
#define OBD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OBD_PIDS_PER_REQUEST 6u
/* Largest answer: service 09 PID 02 with a VIN of EMU_VIN_MAX characters. */
#define OBD_ANSWER_MAX 80u

/* The vehicle as the ECU sees it now. */
typedef struct {
    double rpm;
    double kmh;
    double odometer_km;
    double coolant_c;
    double fuel_level_pct;
    double fuel_rate_lph;
    double run_s;              /* since engine start */
    bool mil;                  /* malfunction indicator lamp */
    const uint8_t *readiness;  /* PID 01 bytes B, C, D */
    const uint16_t *stored;    /* service 03 codes, two bytes each */
    unsigned stored_count;
    const uint16_t *pending;   /* service 07 */
    unsigned pending_count;
    const char *vin;
} obd_state;

/* Answer to `req` (service byte, then PIDs); 0: no answer. */
size_t obd_answer(const obd_state *s, const uint8_t *req, size_t len, uint8_t *out, size_t cap);

/* Whether service 01 answers this PID (the "PIDs supported" bitmaps follow it). */
bool obd_pid_supported(uint8_t pid);

#ifdef __cplusplus
}
#endif
#endif
