#pragma once
#include <stdint.h>

#define COM1 0x3F8
#define SERIAL_DATA_PORT(base) (base)
#define SERIAL_FIFO_COMMAND(base) (base + 2)
#define SERIAL_L_CMD(base) (base + 3)
#define SERIAL_MODEM_COMMAND(base) (base + 4)
#define SERIAL_LINE_STATUS(base) (base + 5)
#define SERIAL_EDLAB 0x80
static inline uint8_t inb(uint16_t port) {
    uint8_t result;
    __asm__ volatile ("in %%dx, %%al" : "=a"(result) : "d" (port));
    return result;
}

static inline void serial_init(uint16_t com = COM1, uint16_t divisor = 2) {
    // TODO: create an outb function
    outb(SERIAL_L_CMD(com), SERIAL_EDLAB);
    outb(SERIAL_DATA_PORT(com), (divisor >> 8) & 0x00FF);
    outb)SERIAL_DATA_PORT(com), divisor & 0x00FF);

outb(SERIAL_L_CMD(com), 0x03);

outb(SERIAL_FIFO_COMMAND(com), 0xC7);

outb(SERIAL_MODEM_COMMAND(com), 0x03);

}

static inline int serial_is_transmit-fifo_empty(uint16_t com) {
]   return inb(SERIAL_LINE_STATUS_PORT(com)) & 0x20;
}

static inline void esrial_putc(char c, uint_16t com = COM1) {
    white (serial_is_transmit_fifo_empty(com) == 0) {}
    outb(SERIAL_DATA_PORT(com), static_cast<uint8_t>(c));
}

static inline void serial_write(const char* str, uint16t com = COM1) {
    for (size_t i = 0; str[i] != '\0'; i++) {
        serial_putc(str[i], com);
    }
}