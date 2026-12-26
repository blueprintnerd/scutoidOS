#include "scone.h"
#include "sys.h"

static Service console = {"console"};
volatile bool interrupt_requested;

// ---- text ----

void console_write(const char *s, size_t n) {
    while (n) {
        Message m;
        m.type = MSG_WRITE;
        size_t part = n < sizeof m.data ? n : sizeof m.data;
        m.size = static_cast<int32_t>(part);
        memcpy(m.data, s, part);
        console.call(&m);
        s += part;
        n -= part;
    }
}

void print(const char *s) { console_write(s, strlen(s)); }

void kprintf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    print(buf);
}

void console_clear() { print("\x1b[2J\x1b[H"); }

// ---- input ----

static Message ask(int type, int64_t a = 0) {
    Message m;
    m.type = type;
    m.a[0] = a;
    m.size = 0;
    console.call(&m);
    return m;
}

Event next_event(uint64_t timeout_ms) {
    Message m = ask(MSG_READ_EVENT, static_cast<int64_t>(timeout_ms));
    if (m.a[0] == Event::KEY) return {Event::KEY, static_cast<int>(m.a[1]), 0, 0, 0};
    if (m.a[0] == Event::MOUSE)
        return {Event::MOUSE, 0, static_cast<int>(m.a[1]), static_cast<int>(m.a[2]), static_cast<int>(m.a[3])};
    return {};
}

int read_key() {
    for (;;) {
        Event e = next_event(3600 * 1000);
        if (e.type == Event::KEY) return e.key;
    }
}

void input_clear() { ask(MSG_CLEAR_EVENTS); }

void mouse_position(int *x, int *y) {
    Message m = ask(MSG_MOUSE_WHERE);
    *x = static_cast<int>(m.a[0]);
    *y = static_cast<int>(m.a[1]);
}

bool check_interrupt() {
    // Asking the kernel takes a while, so only do it occasionally.
    static uint32_t calls;
    if (!interrupt_requested && !(++calls & 255) && sys_pending(N_INTERRUPT)) interrupt_requested = true;
    return interrupt_requested;
}


uint64_t uptime_ms() { return sys_info().uptime_ms; }

int64_t unix_time() {
    SystemInfo i = sys_info();
    return i.boot_time ? i.boot_time + static_cast<int64_t>(i.uptime_ms / 1000) : 0;
}

void sleep_ms(uint64_t ms) {
    uint64_t end = uptime_ms() + ms;
    for (uint64_t now; (now = uptime_ms()) < end && !interrupt_requested;) {
        Message m;
        if (sys_recv(ANYONE, &m, static_cast<int64_t>(end - now)) == 0 && m.type == MSG_NOTIFY && m.a[0] & N_INTERRUPT)
            interrupt_requested = true;
    }
}

// ---- other programs ----

static void foreground(int64_t pid) { ask(MSG_FOREGROUND, pid); }

static const char *fault_text(const Exit &e) {
    switch (e.fault) {
    case Exit::OUT_OF_MEMORY: return "ran out of memory";
    case 0: return "divided by zero";
    case 6: return "ran an invalid instruction";
    case 13: return "did something only the kernel or a driver may do";
    // TODO: implement a real panic screen
    case 14: return "used memory it doesn't own";
    default: return "crashed";
    }
}

static bool run_and_wait(const char *name, int argc, const char *const *argv) {
    int64_t pid = sys_spawn(name, argc, argv);
    if (pid < 0) { kprintf("\x1b[91mcouldn't start %s (error %ld)\x1b[0m\n", name, pid); return false; }
    foreground(pid);
    sys_start(pid);
    if (argc == 3 && !strcmp(argv[1], "-c")) name = argv[2];    // more use than "shell"
    Exit e;
    for (;;) {
        int64_t ended = sys_wait(&e);
        if (ended == pid) break;
        if (ended) continue;
        Message m;
        if (sys_recv(ANYONE, &m) || m.type != MSG_NOTIFY) continue;
        if (m.a[0] & N_KILL) sys_kill(pid);
    }
    foreground(sys_info().pid);
    sys_pending(N_INTERRUPT);
    interrupt_requested = false;
    if (e.fault == Exit::KILLED) kprintf("\x1b[91m%s: killed\x1b[0m\n", name);
    else if (e.fault >= 0)
        kprintf("\x1b[91m%s (pid %d) %s\x1b[0m  [fault %d, rip %lx, address %lx]\n",
                name, e.pid, fault_text(e), e.fault, e.rip, e.address);
    return e.fault < 0;
}

bool run_program(const char *name, int argc, const char *const *argv) {
    bool ok = run_and_wait(name, argc, argv);
    gfx_resume();
    return ok;
}

bool started_by(const char *name) {
    static TaskInfo t[64];
    int64_t n = syscall(SYS_TASKS, as_arg(t), 64);
    int me = sys_info().pid, parent = 0;
    for (int64_t i = 0; i < n; i++) if (t[i].pid == me) parent = t[i].parent;
    for (int64_t i = 0; i < n; i++) if (t[i].pid == parent) return !strcmp(t[i].name, name);
    return false;
}

bool run(const char *line, bool pause) {
    const char *argv[] = {"shell", "-c", line};
    bool ok = run_and_wait("shell", 3, argv);
    if (pause) {
        print("\x1b[90m[press any key to return]\x1b[0m\n");
        read_key();
    }
    gfx_resume();
    return ok;
}
