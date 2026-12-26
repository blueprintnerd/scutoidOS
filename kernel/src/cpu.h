#pragma once
#include <stdint.h>

// GDT, TSS, interrupt table, interrupt controller and timer.

// Registers as saved on the kernel stack by any interrupt (see entry.S).
struct Frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, error;
    uint64_t rip, cs, rflags, rsp, ss;
};

constexpr uint64_t KERNEL_CS = 0x08, USER_DS = 0x18 | 3, USER_CS = 0x20 | 3;
constexpr uint32_t TICK_HZ = 250;               // at most: see clock_ms()

void cpu_init();
uint64_t clock_ms();            // since we booted
void cpu_set_kernel_stack(uint64_t top);        // used when a program is interrupted
void cpu_allow_ports(uint32_t first, uint32_t last, bool allow);
void irq_enable(int line, bool on);
void irq_done(int line);
const char *fault_name(uint64_t vector);
