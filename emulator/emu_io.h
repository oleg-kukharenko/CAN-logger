/* What bus-gen and ecu-sim share around the bus: clock, log line, CAN socket,
 * control FIFO. */
#ifndef EMU_IO_H
#define EMU_IO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint64_t emu_mono_ms(void);

/* One log line on stdout: "<epoch ms> <text>". */
void emu_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* A raw CAN socket bound to `ifname`; -1 with the reason printed. */
int emu_can_open(const char *ifname);

/* Makes the control FIFO anew and opens it for reading (non-blocking); -1
 * with the reason printed. */
int emu_fifo_open(const char *path);

/* Reads what the FIFO holds and calls `on_line` for each complete line. */
typedef struct {
    char buf[256];
    size_t len;
} emu_line_buf;
void emu_fifo_read(int fd, emu_line_buf *b, void (*on_line)(char *line));

/* Writes one line to another program's control FIFO without waiting;
 * 0, or -1 when nobody reads it. */
int emu_fifo_send(const char *path, const char *line);

#ifdef __cplusplus
}
#endif
#endif
