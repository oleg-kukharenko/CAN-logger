/* Command line shared by bus-gen and ecu-sim:
 *
 *   PROGRAM --config FILE --bus NAME --interface IF --control-fifo PATH
 *   PROGRAM --config FILE --check-config
 *
 * Options in any order. The first form runs the bus NAME of the scenario
 * FILE on the CAN interface IF, with the control FIFO PATH (created by the
 * program). The second checks every bus of FILE and prints
 * "FILE: settings accepted". Either way the whole file is checked first. */
#ifndef EMU_CLI_H
#define EMU_CLI_H

#include "emu_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *config;
    const char *bus;
    const char *interface;
    const char *control_fifo;
} emu_cli;

/* Returned by emu_cli_setup when the program is to run. */
#define EMU_CLI_RUN (-1)

/* Parses the command line and reads the settings. Returns EMU_CLI_RUN with
 * *cli and *bus filled in when the program is to run; otherwise the exit
 * status, the outcome already printed: 0 when --check-config accepted the
 * file, EX_USAGE for a wrong command line, EX_CONFIG for wrong settings or an
 * unknown bus. */
int emu_cli_setup(const char *program, int argc, char **argv, emu_cli *cli, emu_bus_config *bus);

#ifdef __cplusplus
}
#endif
#endif
