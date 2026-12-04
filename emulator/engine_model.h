/* The drive cycle of the bench: engine speed and road speed ramp linearly
 * between stop and the running values of bus_gen.engine (full range in
 * ramp_ms), the distance integrates the speed. One model for both modes:
 * bus-gen puts it on the bus as J1939, the OBD-II ECU of ecu-sim answers
 * from it in J1962 mode. */
#ifndef ENGINE_MODEL_H
#define ENGINE_MODEL_H

#include "emu_config.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double rpm, rpm_target;
    double kmh, kmh_target;
    double km;
} emu_engine;

/* Running at the configured values, odometer at `km`. */
void emu_engine_init(emu_engine *e, const emu_bus_gen_config *c, double km);

/* "engine on" / "engine off": the targets; the ramps follow in emu_engine_step. */
void emu_engine_run(emu_engine *e, const emu_bus_gen_config *c, bool on);

/* Advances the model by dt_ms. */
void emu_engine_step(emu_engine *e, const emu_bus_gen_config *c, double dt_ms);

#ifdef __cplusplus
}
#endif
#endif
