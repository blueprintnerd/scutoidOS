#pragma once
#include "abi.h"
#include "cpu.h"
#include "vmm.h"

// Processes. Each has one thread, its own address space, and a kernel stack to
// wait on while it's in a system call.

enum State : uint8_t {
    FREE,               // unused slot
    SUSPENDED,          // spawned but not started
    READY,              // running, or could be
    SENDING,            // waiting for `peer` to receive our message
    RECEIVING,          // waiting for a message from `peer`, or ANYONE
    ZOMBIE,             // ended; waiting for its parent to ask how
};

struct Task {
    State state;
    bool calling;               // SENDING, and wants a reply straight after
    bool driver;                // has been granted hardware: runs ahead of ordinary processes
    int pid, parent;
    char name[16], first[16];   // and its first argument
    AddressSpace space;
    uint64_t pages;             // memory in use
    uint64_t kernel_stack, saved_rsp;
    int64_t peer;
    int64_t result;             // of the system call it was waiting in
    uint64_t deadline;          // by clock_ms(); 0: none
    uint64_t send_order;        // so senders are served first come, first served
    uint32_t pending;           // notifications
    uint64_t next_shared;       // where in USER_SHARED the next mapping goes
    uint64_t cpu_ms;
    Exit exit;
    struct { uint32_t first, last; } ports[4];
    int port_ranges;
    uint32_t irqs;
    uint64_t phys_base, phys_length;
    bool dma;                   // may learn physical addresses
    bool may_kill;              // any process but init, not just its children
    uint64_t watchers;          // bit n: tasks[n] wants to know when this one ends
    Message message;            // on its way out, or just arrived
    alignas(16) uint8_t fpu[512];
};

constexpr int MAX_TASKS = 64;           // as many as there are bits in Task::watchers
extern Task tasks[MAX_TASKS];
extern Task *current;

Task *find_task(int64_t pid);
// Makes a process from a boot module. Returns a pid or an Error.
int64_t task_spawn(const char *name, const char *args, size_t length, int parent);
void task_end(Task *t, int32_t status, int32_t fault, uint64_t rip, uint64_t address);
void task_reap(Task *t);
void notify(Task *t, uint32_t bits);
void wake(Task *t, int64_t result);
// Run something else. Returns when `current` is READY and has been picked again.
void schedule();
void timer_tick();
// Back a heap or stack address with a real page, if that's where it is.
bool fault_in(Task *t, uint64_t address);
// Copy to or from a process's memory. False if any of it isn't valid.
bool copy_in(void *to, uint64_t from_user, size_t n);
bool copy_out(uint64_t to_user, const void *from, size_t n);

extern bool need_schedule;
int64_t system_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d);
void shared_release(Task *t);
void modules_init(volatile limine_module_response *modules);
extern SystemInfo system_info;
