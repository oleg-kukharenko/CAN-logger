/* ecu-sim in J1962 mode: the OBD-II engine ECU (see obd_ecu.c). */
#ifndef OBD_ECU_H
#define OBD_ECU_H

#include "emu_config.h"

/* Runs until SIGTERM or SIGINT; the exit code of ecu-sim. */
int obd_ecu_run(const emu_config *config);

#endif
