/* Data of the ECU's messages that are built once from the settings (J1939-71,
 * J1939-73): VIN, component identification, software identification and the
 * diagnostic messages of the DM1 layout. Separate from ecu-sim so that the
 * bytes can be checked by unit tests.
 *
 * Every function writes at most `cap` bytes to `out` and returns the size of
 * the data, or 0 when it does not fit. */
#ifndef ECU_PAYLOADS_H
#define ECU_PAYLOADS_H

#include "emu_config.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Largest data of these messages: SOFT with every field at full length. */
#define ECU_PAYLOAD_MAX (1u + EMU_SOFT_IDS_MAX * (EMU_FIELD_MAX + 1u))

/* VI (65260): the VIN, then '*'. */
size_t ecu_payload_vin(const emu_ecu_sim_config *cfg, uint8_t *out, size_t cap);

/* CI (65259): make*model*serial number*unit number*. */
size_t ecu_payload_ci(const emu_ecu_sim_config *cfg, uint8_t *out, size_t cap);

/* SOFT (65242): number of fields, then each field followed by '*'. */
size_t ecu_payload_soft(const emu_ecu_sim_config *cfg, uint8_t *out, size_t cap);

/* DM1 (65226), DM2 (65227): lamp status, lamp flash, then per code SPN low 8
 * bits, SPN middle 8 bits, SPN high 3 bits << 5 | FMI, CM 0 | occurrence
 * count. */
size_t ecu_payload_dtc(const emu_dtc_list *list, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
