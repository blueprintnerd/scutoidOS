// NOTE: copy and pasted from the OSdev wiki
#ifndef IO_H
#define IO_H

#include <stdint.h>

// Write an 8-bit value to the specified I/O port
static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile ( "outb %b0, %w1" : : "a"(val), "Nd"(port) : "memory" );
}

// Read an 8-bit value from the specified I/O port
static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ( "inb %w1, %b0" : "=a"(ret) : "Nd"(port) : "memory" );
    return ret;
}

// Optional: Wait a tiny amount of time (1-4 microseconds) for slow legacy I/O
static inline void io_wait(void) {
    outb(0x80, 0);
}

#endif
