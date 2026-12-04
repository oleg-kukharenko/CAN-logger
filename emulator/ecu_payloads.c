#include "ecu_payloads.h"

#include <string.h>

/* Appends `text` and the J1939 field delimiter at *at; false if it does not fit. */
static int put_field(uint8_t *out, size_t cap, size_t *at, const char *text)
{
    size_t n = strlen(text);
    if (*at + n + 1 > cap) return 0;
    memcpy(out + *at, text, n);
    out[*at + n] = '*';
    *at += n + 1;
    return 1;
}

size_t ecu_payload_vin(const emu_ecu_sim_config *cfg, uint8_t *out, size_t cap)
{
    size_t at = 0;
    return put_field(out, cap, &at, cfg->vin) ? at : 0;
}

size_t ecu_payload_ci(const emu_ecu_sim_config *cfg, uint8_t *out, size_t cap)
{
    const emu_component_id *ci = &cfg->component_id;
    size_t at = 0;
    if (!put_field(out, cap, &at, ci->make) || !put_field(out, cap, &at, ci->model) ||
        !put_field(out, cap, &at, ci->serial_number) || !put_field(out, cap, &at, ci->unit_number))
        return 0;
    return at;
}

size_t ecu_payload_soft(const emu_ecu_sim_config *cfg, uint8_t *out, size_t cap)
{
    if (cap < 1) return 0;
    out[0] = cfg->software_id_count;
    size_t at = 1;
    for (unsigned i = 0; i < cfg->software_id_count; i++)
        if (!put_field(out, cap, &at, cfg->software_ids[i])) return 0;
    return at;
}

size_t ecu_payload_dtc(const emu_dtc_list *list, uint8_t *out, size_t cap)
{
    size_t size = 2 + 4 * (size_t)list->code_count;
    if (size > cap) return 0;
    out[0] = list->lamp_status;
    out[1] = list->lamp_flash;
    for (unsigned i = 0; i < list->code_count; i++) {
        const emu_dtc *c = &list->codes[i];
        uint8_t *p = out + 2 + 4 * i;
        p[0] = (uint8_t)c->spn;
        p[1] = (uint8_t)(c->spn >> 8);
        p[2] = (uint8_t)(((c->spn >> 16) & 0x07) << 5 | (c->fmi & 0x1F));
        p[3] = (uint8_t)(c->count & 0x7F);
    }
    return size;
}
