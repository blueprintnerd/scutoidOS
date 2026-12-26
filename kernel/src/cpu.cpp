#include "cpu.h"
#include "io.h"
#include "klib.h"

extern "C" const char interrupt_stubs[];

namespace {

struct [[gnu::packed]] Tss {
    uint32_t reserved0;
    uint64_t rsp[3];
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3, io_map;
    uint8_t ports[8192 + 1];        // a set bit forbids that port
};
alignas(16) Tss tss;
alignas(16) uint8_t double_fault_stack[8192];

uint64_t gdt[7] = {
    0,
    0x00AF9A000000FFFF,     // 0x08 kernel code
    0x00CF92000000FFFF,     // 0x10 kernel data
    0x00CFF2000000FFFF,     // 0x18 user data
    0x00AFFA000000FFFF,     // 0x20 user code
    0, 0,                   // 0x28 TSS
};

struct [[gnu::packed]] Gate {
    uint16_t offset_low, selector;
    uint8_t ist, type;
    uint16_t offset_mid;
    uint32_t offset_high, zero;
};
alignas(16) Gate idt[256];

struct [[gnu::packed]] TablePointer { uint16_t limit; uint64_t base; };

uint16_t irq_mask = 0xFFFF & ~(1 << 0 | 1 << 2);      // timer and the second controller are on

// ---- the time ----
//
// Counting timer interrupts isn't enough: a virtual machine can be too busy to
// deliver them all, and then time would run slow. The CPU counts its cycles by
// itself. We only have to find out how fast, by timing it with the timer.

uint64_t clock_start, cycles_per_ms;

uint64_t cycles() {
    uint32_t lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return uint64_t{hi} << 32 | lo;
}

void clock_init() {
    constexpr uint32_t MS = 20, COUNT = 1193182 / 1000 * MS;
    uint64_t best = 0;
    // Being held up makes it look longer than it was, so the shortest is the best.
    for (int attempt = 0; attempt < 3; attempt++) {
        outb(0x61, static_cast<uint8_t>((inb(0x61) & ~2) | 1));     // timer 2, without the speaker
        outb(0x43, 0xB0);                                           // count down once
        outb(0x42, static_cast<uint8_t>(COUNT & 255));
        outb(0x42, static_cast<uint8_t>(COUNT >> 8));
        uint64_t start = cycles(), n = 0;
        for (int i = 0; i < 10000000 && !(inb(0x61) & 32); i++) {}
        n = cycles() - start;
        if (!best || n < best) best = n;
    }
    cycles_per_ms = best / MS;
    clock_start = cycles();
}

void apply_mask() {
    outb(0x21, static_cast<uint8_t>(irq_mask));
    outb(0xA1, static_cast<uint8_t>(irq_mask >> 8));
}

}

void cpu_init() {
    __asm__ volatile ("cli");
    tss.io_map = __builtin_offsetof(Tss, ports);
    memset(tss.ports, 0xFF, sizeof tss.ports);
    tss.ist[0] = reinterpret_cast<uint64_t>(double_fault_stack + sizeof double_fault_stack);
    auto base = reinterpret_cast<uint64_t>(&tss);
    gdt[5] = (sizeof tss - 1) | (base & 0xFFFFFF) << 16 | 0x89ull << 40 | (base >> 24 & 0xFF) << 56;
    gdt[6] = base >> 32;
    TablePointer gdtr = {sizeof gdt - 1, reinterpret_cast<uint64_t>(gdt)};
    __asm__ volatile (
        "lgdt %0\n"
        "push $0x08\n"
        "lea 1f(%%rip), %%rax\n"
        "push %%rax\n"
        "lretq\n"
        "1: mov $0x10, %%eax\n"
        "mov %%eax, %%ss\n"
        "xor %%eax, %%eax\n"
        "mov %%eax, %%ds\n mov %%eax, %%es\n mov %%eax, %%fs\n mov %%eax, %%gs\n"
        "mov $0x28, %%eax\n"
        "ltr %%ax" : : "m"(gdtr) : "rax", "memory");

    for (int v = 0; v < 256; v++) {
        uint64_t a = reinterpret_cast<uint64_t>(interrupt_stubs) + static_cast<uint64_t>(v) * 16;
        // Programs may only trigger 0x80 themselves.
        idt[v] = {static_cast<uint16_t>(a), KERNEL_CS, static_cast<uint8_t>(v == 8 ? 1 : 0),
                  static_cast<uint8_t>(v == 0x80 ? 0xEE : 0x8E), static_cast<uint16_t>(a >> 16),
                  static_cast<uint32_t>(a >> 32), 0};
    }
    TablePointer idtr = {sizeof idt - 1, reinterpret_cast<uint64_t>(idt)};
    __asm__ volatile ("lidt %0" : : "m"(idtr));

    // Move the PIC's interrupts out of the way of CPU faults, to 32..47.
    const uint8_t setup[4][2] = {{0x11, 0x11}, {32, 40}, {4, 2}, {1, 1}};
    for (int i = 0; i < 4; i++) {
        outb(i ? 0x21 : 0x20, setup[i][0]); io_wait();
        outb(i ? 0xA1 : 0xA0, setup[i][1]); io_wait();
    }
    apply_mask();
    clock_init();

    uint32_t divisor = 1193182 / TICK_HZ;
    outb(0x43, 0x34);
    outb(0x40, static_cast<uint8_t>(divisor));
    outb(0x40, static_cast<uint8_t>(divisor >> 8));
}

uint64_t clock_ms() { return cycles_per_ms ? (cycles() - clock_start) / cycles_per_ms : 0; }

void cpu_set_kernel_stack(uint64_t top) { tss.rsp[0] = top; }

void cpu_allow_ports(uint32_t first, uint32_t last, bool allow) {
    for (uint32_t p = first; p <= last && p < 65536; p++) {
        if (allow) tss.ports[p / 8] = static_cast<uint8_t>(tss.ports[p / 8] & ~(1 << (p % 8)));
        else tss.ports[p / 8] = static_cast<uint8_t>(tss.ports[p / 8] | 1 << (p % 8));
    }
}

void irq_enable(int line, bool on) {
    if (on) irq_mask = static_cast<uint16_t>(irq_mask & ~(1 << line));
    else irq_mask = static_cast<uint16_t>(irq_mask | 1 << line);
    apply_mask();
}

void irq_done(int line) {
    if (line >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

const char *fault_name(uint64_t vector) {
    const char *const names[] = {
        "Divide error", "Debug", "NMI", "Breakpoint", "Overflow", "Bound range", "Invalid opcode",
        "No FPU", "Double fault", "?", "Invalid TSS", "Segment not present", "Stack fault",
        "General protection fault", "Page fault", "?", "x87 error", "Alignment check",
        "Machine check", "SIMD error",
    };
    return vector < sizeof names / sizeof *names ? names[vector] : "Fault";
}
