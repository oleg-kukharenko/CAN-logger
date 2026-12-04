/* J1939 definitions shared by bus-gen, ecu-sim and the settings check: PGNs,
 * default priorities and the identifiers built from them. These are
 * definitions of the standard (J1939-21, -71, -73), not settings. */
#ifndef EMU_IDS_H
#define EMU_IDS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EMU_PGN_REQUEST 59904u
#define EMU_PGN_ACK 59392u
#define EMU_PGN_TP_CM 60416u
#define EMU_PGN_TP_DT 60160u
#define EMU_PGN_EEC1 61444u
#define EMU_PGN_CCVS 65265u
#define EMU_PGN_VD 65248u    /* vehicle distance: trip, total; 0.125 km/bit */
#define EMU_PGN_VDHR 65217u  /* high-resolution distance: total, trip; 5 m/bit */
#define EMU_PGN_HOURS 65253u
#define EMU_PGN_VIN 65260u
#define EMU_PGN_CI 65259u    /* component identification */
#define EMU_PGN_SOFT 65242u  /* software identification */
#define EMU_PGN_DM1 65226u
#define EMU_PGN_DM2 65227u   /* previously active diagnostic trouble codes */
#define EMU_PGN_LFE 65266u
#define EMU_PGN_LFC 65257u
#define EMU_PGN_IO 65244u
#define EMU_PGN_TCO1 65132u
#define EMU_PGN_TD 65254u

#define EMU_PRIO_CONTROL 3u  /* EEC1, TCO1 */
#define EMU_PRIO_DEFAULT 6u
#define EMU_PRIO_TP 7u       /* transport protocol */

#define EMU_ADDRESS_GLOBAL 0xFFu
#define EMU_PDU2_FIRST 240u  /* PDU format from which the PGN carries no destination */

/* Identifier of a PGN from `sa`; `da` is used by PDU1 PGNs only. */
static inline uint32_t emu_j1939_id(unsigned prio, uint32_t pgn, uint8_t da, uint8_t sa)
{
    uint32_t id = ((uint32_t)prio << 26) | (pgn << 8) | sa;
    if (((pgn >> 8) & 0xFFu) < EMU_PDU2_FIRST) id = (id & ~0xFF00u) | ((uint32_t)da << 8);
    return id;
}

#ifdef __cplusplus
}
#endif
#endif
