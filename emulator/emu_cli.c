#include "emu_cli.h"

#include <net/if.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sysexits.h>

static int usage(const char *program, const char *why)
{
    fprintf(stderr,
            "%s: %s\n"
            "usage: %s --config FILE --bus NAME --interface IF --control-fifo PATH\n"
            "       %s --config FILE --check-config\n",
            program, why, program, program);
    return EX_USAGE;
}

/* Stores the value of an option given once; false if it was given before. */
static bool take(const char **slot, const char *value)
{
    if (*slot) return false;
    *slot = value;
    return true;
}

int emu_cli_setup(const char *program, int argc, char **argv, emu_cli *cli, emu_bus_config *bus)
{
    emu_cli c = {0};
    bool check_only = false;
    for (int i = 1; i < argc; i++) {
        const char *opt = argv[i];
        if (!strcmp(opt, "--check-config")) {
            if (check_only) return usage(program, "--check-config given twice");
            check_only = true;
            continue;
        }
        const char **slot = !strcmp(opt, "--config")         ? &c.config
                            : !strcmp(opt, "--bus")          ? &c.bus
                            : !strcmp(opt, "--interface")    ? &c.interface
                            : !strcmp(opt, "--control-fifo") ? &c.control_fifo
                                                             : NULL;
        if (!slot) return usage(program, "unknown option");
        if (i + 1 >= argc || !argv[i + 1][0]) return usage(program, "an option without its value");
        if (!take(slot, argv[++i])) return usage(program, "an option given twice");
    }
    if (!c.config) return usage(program, "--config is required");
    if (check_only && (c.bus || c.interface || c.control_fifo))
        return usage(program, "--check-config takes --config only");
    if (!check_only && (!c.bus || !c.interface || !c.control_fifo))
        return usage(program, "--bus, --interface and --control-fifo are required");
    if (!check_only && strlen(c.interface) >= IF_NAMESIZE)
        return usage(program, "the interface name is too long");

    emu_config all;
    char err[512];
    if (emu_config_load(c.config, &all, err, sizeof err) < 0) {
        fprintf(stderr, "%s\n", err);
        return EX_CONFIG;
    }
    if (check_only) {
        printf("%s: settings accepted\n", c.config);
        return 0;
    }
    const emu_bus_config *found = emu_config_bus(&all, c.bus);
    if (!found) {
        fprintf(stderr, "%s: no bus '%s'; the buses are:", c.config, c.bus);
        for (unsigned i = 0; i < all.bus_count; i++) fprintf(stderr, " %s", all.buses[i].name);
        fputc('\n', stderr);
        return EX_CONFIG;
    }
    *cli = c;
    *bus = *found;
    return EMU_CLI_RUN;
}
