#pragma once
#include <stddef.h>
#include <stdint.h>
#include "io.h"

#define COM1 0x3F8
#define SERIAL_DATA_PORT(base) (base)
#define SERIAL_INTERRUPT_ENABLE(base) (base + 1)
#define SERIAL_FIFO_COMMAND(base) (base + 2)
#define SERIAL_L_CMD(base) (base + 3)
#define SERIAL_MODEM_COMMAND(base) (base + 4)
#define SERIAL_LINE_STATUS(base) (base + 5)
#define SERIAL_SCRATCH(base) (base + 7)
#define SERIAL_EDLAB 0x80

static inline void serial_init(uint16_t com = COM1, uint16_t divisor = 2) {
    outb(SERIAL_INTERRUPT_ENABLE(com), 0x00);
    outb(SERIAL_L_CMD(com), SERIAL_EDLAB);
    // While EDLAB is set, these two ports are the divisor's low and high bytes.
    outb(SERIAL_DATA_PORT(com), divisor & 0x00FF);
    outb(SERIAL_INTERRUPT_ENABLE(com), (divisor >> 8) & 0x00FF);
    outb(SERIAL_L_CMD(com), 0x03);           // 8 bits, no parity, one stop bit
    outb(SERIAL_FIFO_COMMAND(com), 0x07);    // FIFO on, cleared, interrupt on every byte
    outb(SERIAL_MODEM_COMMAND(com), 0x0B);   // DTR, RTS, and OUT2 (needed for interrupts)
}

// Many real machines have no serial port at all.
static inline bool serial_present(uint16_t com = COM1) {
    outb(SERIAL_SCRATCH(com), 0x5A);
    return inb(SERIAL_SCRATCH(com)) == 0x5A;
}

static inline int serial_is_transmit_fifo_empty(uint16_t com) {
    return inb(SERIAL_LINE_STATUS(com)) & 0x20;
}

static inline void serial_putc(char c, uint16_t com = COM1) {
    while (serial_is_transmit_fifo_empty(com) == 0) {}
    outb(SERIAL_DATA_PORT(com), static_cast<uint8_t>(c));
}

static inline void serial_write(const char *str, uint16_t com = COM1) {
    for (size_t i = 0; str[i] != '\0'; i++) {
        serial_putc(str[i], com);
    }
}
