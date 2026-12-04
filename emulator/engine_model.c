#include "engine_model.h"

#define MS_PER_HOUR 3600000.0

void emu_engine_init(emu_engine *e, const emu_bus_gen_config *c, double km)
{
    e->rpm = e->rpm_target = c->engine_rpm;
    e->kmh = e->kmh_target = c->speed_kmh;
    e->km = km;
}

void emu_engine_run(emu_engine *e, const emu_bus_gen_config *c, bool on)
{
    e->rpm_target = on ? c->engine_rpm : 0;
    e->kmh_target = on ? c->speed_kmh : 0;
}

/* Moves `value` towards `target` by at most `step`. */
static double approach(double value, double target, double step)
{
    if (value < target) return target - value < step ? target : value + step;
    return value - target < step ? target : value - step;
}

void emu_engine_step(emu_engine *e, const emu_bus_gen_config *c, double dt_ms)
{
    const double share = dt_ms / c->ramp_ms;
    e->rpm = approach(e->rpm, e->rpm_target, c->engine_rpm * share);
    e->kmh = approach(e->kmh, e->kmh_target, c->speed_kmh * share);
    e->km += e->kmh * dt_ms / MS_PER_HOUR;
}
