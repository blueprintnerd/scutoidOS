#include "io.h"
#include "scone.h"
#include "sys.h"

// The first program, started by the kernel. It starts the servers, lets each
// driver use only the hardware it needs, tells programs where to find them, and
// starts them again if they crash.

namespace {

struct ServiceInfo {
    const char *name;
    uint64_t first_port, last_port;     // 0: none
    int irqs[2];                        // 0: none
    bool screen;
    bool keep;                          // restart it even if it ends normally
    int pid = 0;
    int crashes = 0;
    uint64_t started = 0;
};

ServiceInfo services[] = {
    {"console", 0, 0, {0, 0}, true, true},
    {"ps2", 0x60, 0x64, {1, 12}, false, true},
    {"serial", 0x3F8, 0x3FF, {4, 0}, false, false},     // stops by itself if there's no serial port
    {"shell", 0, 0, {0, 0}, false, true},
};

void start(ServiceInfo &s) {
    const char *argv[] = {s.name};
    int64_t pid = sys_spawn(s.name, 1, argv);
    if (pid < 0) return;
    s.pid = static_cast<int>(pid);
    s.started = uptime_ms();
    if (s.first_port) sys_grant(pid, GRANT_PORTS, s.first_port, s.last_port);
    for (int irq : s.irqs) if (irq) sys_grant(pid, GRANT_IRQ, static_cast<uint64_t>(irq));
    if (s.screen) {
        SystemInfo i = sys_info();
        sys_grant(pid, GRANT_MEMORY, i.fb_address, uint64_t{i.fb_pitch} * i.fb_height);
    }
    sys_start(pid);
}

// init can't print through the console itself, as it must never wait for a
// server that might be waiting for it. The shell passes on the bad news.
void child_ended(const Exit &e) {
    for (ServiceInfo &s : services) {
        if (s.pid != e.pid) continue;
        s.pid = 0;
        if (e.fault < 0 && !s.keep) return;
        // Something that can't stay up for a second isn't worth retrying forever.
        s.crashes = uptime_ms() - s.started < 1000 ? s.crashes + 1 : 0;
        if (s.crashes < 5) start(s);
        return;
    }
}

ServiceInfo *find(Message &m) {
    m.data[sizeof m.data - 1] = '\0';
    for (ServiceInfo &s : services) if (m.size > 0 && !strcmp(s.name, m.data)) return &s;
    return nullptr;
}

}

int main(int, char **) {
    sys_grant(INIT_PID, GRANT_PORTS, 0xCF9, 0xCF9);     // chipset reset
    sys_grant(INIT_PID, GRANT_PORTS, 0x604, 0x605);     // QEMU's power switch
    for (ServiceInfo &s : services) start(s);
    for (;;) {
        Message m;
        if (sys_recv(ANYONE, &m)) continue;
        switch (m.type) {
        case MSG_NOTIFY: {
            if (m.from != KERNEL_PID) break;        // anyone can send a message that looks like this
            Exit e;
            while (sys_wait(&e) > 0) child_ended(e);
            continue;
        }
        case MSG_LOOKUP: {
            ServiceInfo *s = find(m);
            m.a[0] = s ? s->pid : 0;
            break;
        }
        case MSG_RESTART: {
            ServiceInfo *s = find(m);
            m.a[0] = s != nullptr;
            if (s && s->pid) { s->crashes = 0; sys_kill(s->pid); }     // child_ended() starts it again
            else if (s) start(*s);
            break;
        }
        case MSG_REBOOT: outb(0xCF9, 0x02); outb(0xCF9, 0x06); break;
        case MSG_SHUTDOWN: outw(0x604, 0x2000); break;
        default: break;
        }
        sys_reply(m.from, &m);
    }
}
