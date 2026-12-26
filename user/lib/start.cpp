#include "scone.h"
#include "sys.h"

void heap_start();

extern "C" void (*__init_array_start[])();
extern "C" void (*__init_array_end[])();

// The kernel starts programs here. args is argv, joined with '\0's.
extern "C" [[noreturn, gnu::used, gnu::force_align_arg_pointer]] void _start(char *args, size_t length) {
    static char *argv[33];
    int argc = 0;
    for (size_t i = 0; i < length && argc < 32; i += strlen(args + i) + 1) argv[argc++] = args + i;
    heap_start();
    for (auto *f = __init_array_start; f < __init_array_end; f++) (*f)();
    sys_exit(main(argc, argv));
}

int64_t sys_spawn(const char *name, int argc, const char *const *argv) {
    static char args[ARGS_MAX];
    size_t n = 0;
    for (int i = 0; i < argc; i++) {
        size_t len = strlen(argv[i]) + 1;
        if (n + len > sizeof args) return E_INVALID;
        memcpy(args + n, argv[i], len);
        n += len;
    }
    return syscall(SYS_SPAWN, as_arg(name), as_arg(args), n);
}

int64_t lookup_service(const char *name) {
    Message m;
    m.type = MSG_LOOKUP;
    m.size = static_cast<int32_t>(strlen(name)) + 1;
    memcpy(m.data, name, static_cast<size_t>(m.size));
    return sys_call(INIT_PID, &m) == 0 ? m.a[0] : 0;
}

int64_t find_service(const char *name) {
    for (;;) {
        if (int64_t pid = lookup_service(name)) return pid;
        Message m;
        sys_recv(INIT_PID, &m, 10);         // it never sends, so this is a short sleep
    }
}

int64_t Service::call(Message *m) {
    Message copy = *m;
    for (;;) {
        if (!pid) pid = find_service(name);
        int64_t r = sys_call(pid, m);
        if (r != E_DEAD) return r;
        pid = 0;
        *m = copy;
    }
}

void Service::send(Message *m) {
    do { if (!pid) pid = find_service(name); }
    while (sys_send(pid, m) == E_DEAD && !(pid = 0));
}
