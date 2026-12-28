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

static int started;                 // programs we didn't wait for, and haven't heard the end of
static bool report(const Exit &e, const char *name);

static Event read_event(uint64_t timeout_ms, bool terminal_only) {
    Exit e;
    while (started && sys_wait(&e) > 0) { started--; report(e, "a program"); }
    static int64_t known;           // the console that knows about our windows
    for (;;) {
        if (!console.pid) console.pid = find_service("console");
        if (known && known != console.pid) gfx_restore();       // it was restarted
        known = console.pid;
        Message m;
        m.type = MSG_READ_EVENT;
        m.size = 0;
        m.a[0] = static_cast<int64_t>(timeout_ms);
        m.a[1] = terminal_only;
        if (sys_call(console.pid, &m) == E_DEAD) { console.pid = 0; continue; }
        int a = static_cast<int>(m.a[1]), window = gfx_window(static_cast<int>(m.a[4]));
        if (m.a[0] == Event::KEY || m.a[0] == Event::PRESS || m.a[0] == Event::RELEASE)
            return {static_cast<Event::Type>(m.a[0]), a, 0, 0, 0, window};
        if (m.a[0] == Event::MOUSE) return {Event::MOUSE, 0, a, static_cast<int>(m.a[2]), static_cast<int>(m.a[3]), window};
        return {static_cast<Event::Type>(m.a[0]), 0, 0, 0, 0, window};
    }
}

Event next_event(uint64_t timeout_ms) { return read_event(timeout_ms, false); }

int terminal_key() {
    for (;;) {
        Event e = read_event(3600 * 1000, true);
        if (e.type == Event::KEY) return e.key;
    }
}

int read_key() {
    for (;;) {
        Event e = next_event(3600 * 1000);
        if (e.type == Event::KEY) return e.key;
    }
}

void input_clear() { ask(MSG_CLEAR_EVENTS); }

void mouse_position(int *x, int *y) {
    Message m = ask(MSG_MOUSE_WHERE, gfx_server_window());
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

// Tell the console who the child is before it runs, so it knows which terminal it's in.
static int64_t spawn(const char *name, int argc, const char *const *argv, StartKind kind, const char *title) {
    const AppInfo *app = find_app(name);
    const char *args[33] = {name};
    if (app && app->python[0]) {            // it's the python program that runs it
        for (int i = 1; i < argc && i < 33; i++) args[i] = argv[i];
        argc = argc < 1 ? 1 : argc > 33 ? 33 : argc;
        argv = args;
    }
    if (const AppInfo *t = find_app(title)) title = t->name;
    int64_t pid = sys_spawn(argv == args ? "python" : name, argc, argv);
    if (pid < 0) { kprintf("\x1b[91mcouldn't start %s (error %ld)\x1b[0m\n", name, pid); return pid; }
    Message m;
    m.type = MSG_STARTING;
    m.a[0] = pid;
    m.a[1] = kind;
    ksnprintf(m.data, 64, "%s", title);
    m.size = static_cast<int32_t>(strlen(m.data)) + 1;
    console.call(&m);
    sys_start(pid);
    return pid;
}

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

// Says so if it didn't end normally.
static bool report(const Exit &e, const char *name) {
    if (e.fault == Exit::KILLED) kprintf("\x1b[91m%s: killed\x1b[0m\n", name);
    else if (e.fault >= 0)
        kprintf("\x1b[91m%s (pid %d) %s\x1b[0m  [fault %d, rip %lx, address %lx]\n",
                name, e.pid, fault_text(e), e.fault, e.rip, e.address);
    return e.fault < 0;
}

bool run_program(const char *name, int argc, const char *const *argv) {
    const char *shown = argc == 3 && !strcmp(argv[1], "-c") ? argv[2] : name;      // more use than "shell"
    // From a window, it gets a terminal of its own: ours may well be hidden.
    int64_t pid = spawn(name, argc, argv, gfx_active() ? START_TERMINAL : START_FOREGROUND, shown);
    if (pid < 0) return false;
    Exit e;
    for (;;) {
        int64_t ended = sys_wait(&e);
        if (ended == pid) break;
        if (ended) { if (started) started--; report(e, "a program"); continue; }
        Message m;
        sys_recv(ANYONE, &m);
    }
    sys_pending(N_INTERRUPT);
    interrupt_requested = false;
    return report(e, shown);
}

bool start_program(const char *name, int argc, const char *const *argv) {
    if (spawn(name, argc, argv, START_TERMINAL, name) < 0) return false;
    started++;
    return true;
}

bool launch(const char *line) {
    const char *argv[] = {"shell", "-c", line};
    if (spawn("shell", 3, argv, START_TERMINAL, line) < 0) return false;
    started++;
    return true;
}

bool run_in_background(const char *line) {
    const char *argv[] = {"shell", "-c", line};
    if (spawn("shell", 3, argv, START_BACKGROUND, line) < 0) return false;
    started++;
    return true;
}

bool open_terminal() {
    const char *argv[] = {"shell", "-w"};
    if (spawn("shell", 2, argv, START_SHELL, "Terminal") < 0) return false;
    started++;
    return true;
}

bool started_by(const char *name) {
    static TaskInfo t[64];
    int64_t n = syscall(SYS_TASKS, as_arg(t), 64);
    int me = sys_info().pid, parent = 0;
    for (int64_t i = 0; i < n; i++) if (t[i].pid == me) parent = t[i].parent;
    for (int64_t i = 0; i < n; i++) if (t[i].pid == parent) return !strcmp(strcmp(t[i].name, "python") ? t[i].name : t[i].first, name);
    return false;
}

bool run(const char *line, bool pause) {
    const char *argv[] = {"shell", "-c", line};
    bool ok = run_program("shell", 3, argv);
    if (pause && !gfx_active()) {           // a terminal of its own stays open by itself
        print("\x1b[90m[press any key to return]\x1b[0m\n");
        read_key();
    }
    return ok;
}

// ---- everyone's windows ----

bool next_window(WindowInfo *w) {
    Message m = ask(MSG_WINDOW_NEXT, w->id);
    if (!m.a[0] || m.size != sizeof w->title) return false;
    w->id = static_cast<int>(m.a[0]);
    w->focused = m.a[1] & WINDOW_FOCUSED;
    w->minimized = m.a[1] & WINDOW_MINIMIZED;
    w->terminal = m.a[1] & WINDOW_IS_TERMINAL;
    w->color = static_cast<uint32_t>(m.a[2]);
    memcpy(w->title, m.data, sizeof w->title);
    return true;
}

static void act(int id, WindowAction what) {
    Message m;
    m.type = MSG_WINDOW_DO;
    m.a[0] = id;
    m.a[1] = what;
    m.size = 0;
    console.call(&m);
}
void focus_window(int id) { act(id, WINDOW_FOCUS); }
void minimize_window(int id) { act(id, WINDOW_MINIMIZE); }
void close_window(int id) { act(id, WINDOW_CLOSE); }
