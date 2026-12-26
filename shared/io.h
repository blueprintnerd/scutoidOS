#pragma once
#include <stdint.h>

// Port I/O and a few CPU helpers.

static inline uint8_t inb(uint16_t port) {
    uint8_t result;
    __asm__ volatile ("in %%dx, %%al" : "=a"(result) : "d"(port));
    return result;
}

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("out %%al, %%dx" : : "a"(value), "d"(port));
}

static inline void outw(uint16_t port, uint16_t value) {
    __asm__ volatile ("out %%ax, %%dx" : : "a"(value), "d"(port));
}

static inline uint32_t inl(uint16_t port) {
    uint32_t result;
    __asm__ volatile ("in %%dx, %%eax" : "=a"(result) : "d"(port));
    return result;
}

static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile ("out %%eax, %%dx" : : "a"(value), "d"(port));
}

// Old hardware needs a tiny pause between some port writes.
static inline void io_wait() { outb(0x80, 0); }

static inline uint64_t rdtsc() {
    uint32_t lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return (static_cast<uint64_t>(hi) << 32) | lo;
}

[[noreturn]] static inline void halt_forever() {
    for (;;) __asm__ volatile ("cli; hlt");
}
