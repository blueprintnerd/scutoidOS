#include "shell.h"
#include "sys.h"

COMMAND(help, "list the commands") {
    const Command *last = nullptr;
    // Print in alphabetical order: repeatedly find the next name after `last`.
    for (;;) {
        const Command *next = nullptr;
        for (const Command *c = commands_start; c < commands_end; c++)
            if ((!last || strcmp(c->name, last->name) > 0) && (!next || strcmp(c->name, next->name) < 0)) next = c;
        if (!next) break;
        kprintf("  \x1b[96m%-10s\x1b[0m %s\n", next->name, next->help);
        last = next;
    }
    if (*program_list) {
        print("Programs:\n ");
        for (const char *const *p = program_list; *p; p++) kprintf(" \x1b[93m%s\x1b[0m", *p);
        print("\n");
    }
    print("Python scripts (type the name to run one):\n ");
    for (const Script *s = scripts_start; s < scripts_end; s++) kprintf(" \x1b[95m%s\x1b[0m", s->name);
    print("\n");
}

COMMAND(clear, "clear the screen") { console_clear(); }

COMMAND(echo, "print its arguments") {
    for (int i = 1; i < argc; i++) kprintf("%s%s", i > 1 ? " " : "", argv[i]);
    print("\n");
}

COMMAND(mem, "show memory use") {
    SystemInfo i = sys_info();
    kprintf("%lu KiB used of %lu KiB\n", (i.memory_total - i.memory_free) / 1024, i.memory_total / 1024);
}

COMMAND(uptime, "show how long scone has been running") {
    uint64_t s = uptime_ms() / 1000;
    kprintf("%lu:%02lu:%02lu\n", s / 3600, s / 60 % 60, s % 60);
}

COMMAND(ps, "list the running processes") {
    static TaskInfo t[64];
    int64_t n = syscall(SYS_TASKS, as_arg(t), 64);
    print("  pid parent  name       memory     cpu  state\n");
    for (int64_t i = 0; i < n; i++)
        kprintf("%5d %6d  %-8s %6lu K %4lu.%02lu  %s\n", t[i].pid, t[i].parent, t[i].name, t[i].memory / 1024,
                t[i].cpu_ms / 1000, t[i].cpu_ms / 10 % 100,
                t[i].state == 'r' ? "running" : t[i].state == 'z' ? "ended" : t[i].state == 's' ? "not started" : "waiting");
}

static bool ask_init(int type, const char *name = "") {
    Message m;
    m.type = type;
    m.size = static_cast<int32_t>(strlen(name)) + 1;
    if (m.size > static_cast<int32_t>(sizeof m.data)) return false;
    memcpy(m.data, name, static_cast<size_t>(m.size));
    return sys_call(INIT_PID, &m) == 0 && m.a[0];
}

COMMAND(restart, "stop a server and start it again: console, ps2, serial or shell") {
    if (argc < 2) { print("usage: restart NAME\n"); return; }
    if (!ask_init(MSG_RESTART, argv[1])) { kprintf("restart: no server called '%s'\n", argv[1]); return; }
    kprintf("%s is now pid %ld\n", argv[1], find_service(argv[1]));
}

COMMAND(crash, "misbehave on purpose, to show that only this process dies") {
    const char *how = argc > 1 ? argv[1] : "memory";
    if (!strcmp(how, "memory")) { volatile uint64_t bad = 8; *reinterpret_cast<volatile int *>(bad) = 1; }
    else if (!strcmp(how, "kernel")) *reinterpret_cast<volatile int *>(0xffffffff80000000) = 1;
    else if (!strcmp(how, "port")) __asm__ volatile ("outb %%al, $0x64" : : "a"(0xFE));
    else if (!strcmp(how, "cli")) __asm__ volatile ("cli");
    else if (!strcmp(how, "loop")) for (;;) {}
    else print("usage: crash [memory|kernel|port|cli|loop]\n");
}

COMMAND(reboot, "restart the machine") { ask_init(MSG_REBOOT); }

COMMAND(shutdown, "power off (QEMU only)") {
    ask_init(MSG_SHUTDOWN);
    print("Couldn't power off. It's safe to switch the machine off yourself.\n");
}
