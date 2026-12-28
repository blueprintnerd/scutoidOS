#include "shell.h"
#include "sys.h"

COMMAND(help, "list the commands") {
    const Command *last = nullptr;
    
    for (;;) {
        const Command *next = nullptr;
        for (const Command *c = commands_start; c < commands_end; c++)
            if ((!last || strcmp(c->name, last->name) > 0) && (!next || strcmp(c->name, next->name) < 0)) next = c;
        if (!next) break;
        kprintf("  \x1b[96m%-10s\x1b[0m %s\n", next->name, next->help);
        last = next;
    }
}
COMMAND(cls, "clear the screen") { console_clear(); }
COMMAND(clear, "this can also clear the screen") { console_clear(); }

COMMAND(echo, "print its arguments") {
    for (int i = 1; i < argc; i++) kprintf("%s%s", i > 1 ? " " : "", argv[i]);
    print("\n");
}

COMMAND(mem, "show memory use") {
    SystemInfo i = sys_info();
    kprintf("%lu KiB used of %lu KiB\n", (i.memory_total - i.memory_free) / 1024, i.memory_total / 1024);
}


// In hundredths of a MB, rounded, as kprintf has no decimals.
static uint64_t mb100(uint64_t bytes) { return (bytes * 100 + (1 << 19)) >> 20; }

COMMAND(ps, "list the running processes and the memory in use") {
    static TaskInfo t[64];
    int64_t n = syscall(SYS_TASKS, as_arg(t), 64);
    print("  pid parent  name                memory      cpu  state\n");
    for (int64_t i = 0; i < n; i++)
        kprintf("%5d %6d  %-15s %4lu.%02lu MB  %4lu.%02lu  %s\n", t[i].pid, t[i].parent,
                strcmp(t[i].name, "python") ? t[i].name : t[i].first, mb100(t[i].memory) / 100, mb100(t[i].memory) % 100,
                t[i].cpu_ms / 1000, t[i].cpu_ms / 10 % 100,
                t[i].state == 'r' ? "running" : t[i].state == 'z' ? "ended" : t[i].state == 's' ? "not started" : "waiting");
    SystemInfo info = sys_info();
    const struct { const char *what; uint64_t size; } rows[] = {
        {"Total RAM", info.memory_installed},
        {"used by programs", info.memory_total - info.memory_free},
        {"taken at startup", info.memory_installed - info.memory_total},     // the firmware, the kernel, and the boot files
        {"free", info.memory_free}};
    print("\n");
    for (auto &r : rows) kprintf("  %-20s %5lu.%02lu MB\n", r.what, mb100(r.size) / 100, mb100(r.size) % 100);
}

static bool ask_init(int type, const char *name = "") {
    Message m;
    m.type = type;
    m.size = static_cast<int32_t>(strlen(name)) + 1;
    if (m.size > static_cast<int32_t>(sizeof m.data)) return false;
    memcpy(m.data, name, static_cast<size_t>(m.size));
    return sys_call(INIT_PID, &m) == 0 && m.a[0];
}

// NOTES: this works with console, ps2, serial, and shell
COMMAND(restart, "stop a service and start it again.") {
    if (argc < 2) { print("usage: restart NAME\n"); return; }
    if (!ask_init(MSG_RESTART, argv[1])) { kprintf("restart: no server called '%s'\n", argv[1]); return; }
    kprintf("%s is now pid %ld\n", argv[1], find_service(argv[1]));
}


COMMAND(crash, "cause a program to crash") {
    const char *how = argc > 1 ? argv[1] : "memory";
    if (!strcmp(how, "memory")) { volatile uint64_t bad = 8; *reinterpret_cast<volatile int *>(bad) = 1; }
    else if (!strcmp(how, "kernel")) *reinterpret_cast<volatile int *>(0xffffffff80000000) = 1;
    else if (!strcmp(how, "port")) __asm__ volatile ("outb %%al, $0x64" : : "a"(0xFE));
    else if (!strcmp(how, "cli")) __asm__ volatile ("cli");
    else if (!strcmp(how, "loop")) for (;;) {}
    else print("usage: crash\n");
}

COMMAND(reboot, "restart the machine") { ask_init(MSG_REBOOT); }

COMMAND(shutdown, "power off") {
    ask_init(MSG_SHUTDOWN);
    print("Couldn't power off. It's safe to switch the machine off yourself.\n");
}
