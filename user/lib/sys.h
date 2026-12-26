#pragma once
#include <stddef.h>
#include "abi.h"

// System calls. See shared/abi.h for what each one does.

static inline int64_t syscall(uint64_t number, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0) {
    int64_t result;
    register uint64_t r10 __asm__ ("r10") = d;
    __asm__ volatile ("int $0x80" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10) : "memory");
    return result;
}
template <class T> static inline uint64_t as_arg(T *p) { return reinterpret_cast<uint64_t>(p); }

[[noreturn]] static inline void sys_exit(int status) { for (;;) syscall(SYS_EXIT, static_cast<uint64_t>(status)); }
static inline int64_t sys_send(int64_t pid, Message *m) { return syscall(SYS_SEND, static_cast<uint64_t>(pid), as_arg(m)); }
static inline int64_t sys_call(int64_t pid, Message *m) { return syscall(SYS_CALL, static_cast<uint64_t>(pid), as_arg(m)); }
static inline int64_t sys_reply(int64_t pid, Message *m) { return syscall(SYS_REPLY, static_cast<uint64_t>(pid), as_arg(m)); }
static inline int64_t sys_recv(int64_t from, Message *m, int64_t timeout_ms = FOREVER) {
    return syscall(SYS_RECV, static_cast<uint64_t>(from), as_arg(m), static_cast<uint64_t>(timeout_ms));
}
static inline int64_t sys_notify(int64_t pid, uint32_t bits) { return syscall(SYS_NOTIFY, static_cast<uint64_t>(pid), bits); }
static inline uint32_t sys_pending(uint32_t mask) { return static_cast<uint32_t>(syscall(SYS_PENDING, mask)); }
static inline int64_t sys_start(int64_t pid) { return syscall(SYS_START, static_cast<uint64_t>(pid)); }
static inline int64_t sys_kill(int64_t pid) { return syscall(SYS_KILL, static_cast<uint64_t>(pid)); }
static inline int64_t sys_wait(Exit *e) { return syscall(SYS_WAIT, as_arg(e)); }
static inline int64_t sys_grant(int64_t pid, Grant what, uint64_t a, uint64_t b = 0) {
    return syscall(SYS_GRANT, static_cast<uint64_t>(pid), what, a, b);
}
static inline SystemInfo sys_info() { SystemInfo i; syscall(SYS_INFO, as_arg(&i)); return i; }

// Start a program from the boot modules. It won't run until sys_start().
int64_t sys_spawn(const char *name, int argc, const char *const *argv);

// The pid of a service such as "console", waiting for it to start if need be.
int64_t find_service(const char *name);

// The same without waiting: 0 if it isn't running.
int64_t lookup_service(const char *name);

// Calls or sends to a service by name. If it has crashed, waits for init to
// restart it and tries again.
struct Service {
    const char *name;
    int64_t pid = 0;
    int64_t call(Message *m);
    void send(Message *m);
};

// ---- shared by the files in user/lib ----
void gfx_restore();                 // open our windows again, after the console was restarted
int gfx_window(int server_id);      // the console's number for one of our windows -> gfx_open()'s
int gfx_server_window();            // the console's number for the one we're drawing in, or 0
int terminal_key();                 // read_key(), even if we have a window
bool run_in_background(const char *line);   // in the same terminal, which stays ours
