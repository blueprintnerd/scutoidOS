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
    bool disk = false;                  // gets the disk controllers
    int pid = 0;
    int crashes = 0;
    uint64_t started = 0;
};

ServiceInfo services[] = {
    {"console", 0, 0, {0, 0}, true, true},
    {"ps2", 0x60, 0x64, {1, 12}, false, true},
    {"serial", 0x3F8, 0x3FF, {4, 0}, false, false},     // stops by itself if there's no serial port
    {"disk", 0, 0, {0, 0}, false, false, true},         // only started if there's a controller
    {"fat32", 0, 0, {0, 0}, false, true},
    {"shell", 0, 0, {0, 0}, false, true},
};

// ---- PCI: finding out what's plugged in ----

uint64_t disk_registers;                // of the SATA controller, or 0 if there isn't one
bool ide;                               // is there an older IDE controller?
uint32_t ide_dma;                       // the ports for letting it use memory by itself, or 0

uint32_t pci_address(uint32_t device, uint32_t offset) { return 1u << 31 | device << 8 | offset; }
uint32_t pci_read(uint32_t device, uint32_t offset) { outl(0xCF8, pci_address(device, offset)); return inl(0xCFC); }
void pci_write(uint32_t device, uint32_t offset, uint32_t value) { outl(0xCF8, pci_address(device, offset)); outl(0xCFC, value); }

// Finds a SATA (AHCI) controller, and lets it use memory by itself. Virtual machines often have IDE instead, or both.
void find_disk_controllers() {
    for (uint32_t device = 0; device < 65536; device++) {       // bus, slot and function in one number
        if (pci_read(device, 0) == 0xFFFFFFFF) { if (!(device & 7)) device |= 7; continue; }        // nothing here
        uint32_t kind = pci_read(device, 8) >> 8;
        if (kind == 0x010601 && !disk_registers) {
            if (uint32_t address = pci_read(device, 0x24) & ~0xFFFu) {
                pci_write(device, 4, (pci_read(device, 4) & 0xFFFF) | 1 << 1 | 1 << 2 | 1 << 10);   // no interrupts: we ask
                disk_registers = address;
            }
        }
        if (kind >> 8 == 0x0101 && !(kind & 5) && !ide) {       // 5: it isn't at the usual ports
            ide = true;
            uint32_t ports = pci_read(device, 0x20);
            if (kind & 0x80 && ports & 1) ide_dma = ports & 0xFFF0;
            pci_write(device, 4, (pci_read(device, 4) & 0xFFFF) | 1 | (ide_dma ? 1 << 2 : 0));
        }
        if (!(device & 7) && !(pci_read(device, 12) >> 16 & 0x80)) device |= 7;                     // only one function
    }
}

void start(ServiceInfo &s) {
    if (s.disk && !disk_registers && !ide) return;
    char address[24], dma[24] = "";
    ksnprintf(address, sizeof address, "%lu", disk_registers);
    if (ide) ksnprintf(dma, sizeof dma, "%u", ide_dma);
    const char *argv[] = {s.name, address, dma};
    int64_t pid = sys_spawn(s.name, s.disk ? 3 : 1, argv);
    if (pid < 0) return;
    s.pid = static_cast<int>(pid);
    s.started = uptime_ms();
    if (s.first_port) sys_grant(pid, GRANT_PORTS, s.first_port, s.last_port);
    for (int irq : s.irqs) if (irq) sys_grant(pid, GRANT_IRQ, static_cast<uint64_t>(irq));
    if (s.screen) {
        SystemInfo i = sys_info();
        sys_grant(pid, GRANT_MEMORY, i.fb_address, uint64_t{i.fb_pitch} * i.fb_height);
        sys_grant(pid, GRANT_KILL, 0);          // for closing windows that don't answer
    }
    if (s.disk) {
        if (disk_registers) sys_grant(pid, GRANT_MEMORY, disk_registers, 4096);
        if (disk_registers || ide_dma) sys_grant(pid, GRANT_DMA, 0);
        if (ide_dma) sys_grant(pid, GRANT_PORTS, ide_dma, ide_dma + 15);
        static constexpr uint64_t CABLES[] = {0x1F0, 0x170};
        if (ide) for (uint64_t ports : CABLES) {
            sys_grant(pid, GRANT_PORTS, ports, ports + 7);
            sys_grant(pid, GRANT_PORTS, ports + 0x206, ports + 0x206);
        }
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
    sys_grant(INIT_PID, GRANT_PORTS, 0xCF8, 0xCFF);     // PCI, and the chipset's reset switch at 0xCF9
    sys_grant(INIT_PID, GRANT_PORTS, 0x604, 0x605);     // QEMU's power switch
    sys_grant(INIT_PID, GRANT_PORTS, 0x4004, 0x4005);   // VirtualBox's
    find_disk_controllers();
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
            if (s && s->pid) { s->crashes = 0; sys_kill(s->pid); }
            else if (s) start(*s);
            break;
        }
        case MSG_REBOOT: outb(0xCF9, 0x02); outb(0xCF9, 0x06); break;
        case MSG_SHUTDOWN: outw(0x604, 0x2000); outw(0x4004, 0x3400); break;
        default: break;
        }
        sys_reply(m.from, &m);
    }
}
