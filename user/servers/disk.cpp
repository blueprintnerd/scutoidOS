#include "io.h"
#include "scone.h"
#include "sys.h"

// Driver for SATA disks, through an AHCI controller. init finds the controller,
// lets us use its registers, and passes their address as argv[1].
//
// The controller copies to and from memory by itself (DMA). It only knows real
// addresses, so SYS_PHYSICAL tells us where our memory really is. Only the fat32
// server may use the disk: anyone else could read or wreck everybody's files.

namespace {

constexpr int MAX_PORTS = 30, MAX_DISKS = 4;        // ports that fit in one page of registers
constexpr uint32_t SECTOR = 512, BUFFER = 64 * 1024;

struct Port {                       // the registers for one disk
    uint32_t list, list_high, received, received_high, interrupts, interrupt_enable, command, reserved;
    uint32_t task_file, signature, status, control, error, active, issue, more[17];
};
static_assert(sizeof(Port) == 0x80);
struct Registers {
    uint32_t capabilities, control, interrupts, ports, more[60];
    Port port[MAX_PORTS];
};
enum : uint32_t { START = 1, SPIN_UP = 2, POWER_UP = 4, RECEIVE = 16, RECEIVING_NOW = 1 << 14, RUNNING = 1 << 15 };

// What the controller reads and writes, for one disk.
struct alignas(4096) Shared {
    volatile uint32_t header[8 * 32];           // 32 commands. We only use the first.
    volatile uint8_t received[256];
    volatile uint8_t command[128];              // the command itself, then where the data goes:
    volatile uint32_t data_address, data_address_high, reserved, data_bytes;
};

volatile Registers *registers;
Shared *shared;
uint8_t *buffer;
uint64_t shared_address, buffer_address;
int64_t buffer_id;

struct Disk { volatile Port *port; Shared *shared; uint64_t address, sectors; } disks[MAX_DISKS];
int disk_count;

void pause() { Message m; sys_recv(INIT_PID, &m, 1); }      // init never sends anything, so this is a short sleep

// Usually it's ready almost at once. Give other programs a turn if it isn't.
template <class F> bool wait_until(F done, uint64_t limit_ms) {
    for (int i = 0; i < 2000; i++) if (done()) return true;
    for (uint64_t end = uptime_ms() + limit_ms; uptime_ms() < end; pause()) if (done()) return true;
    return done();
}

bool stop(volatile Port *p) {
    p->command = p->command & ~START;
    if (!wait_until([&] { return !(p->command & RUNNING); }, 500)) return false;
    p->command = p->command & ~RECEIVE;
    return wait_until([&] { return !(p->command & RECEIVING_NOW); }, 500);
}

bool start(volatile Port *p) {
    p->error = ~0u;
    p->interrupts = ~0u;
    p->command = p->command | RECEIVE;
    if (!wait_until([&] { return !(p->task_file & 0x88); }, 5000)) return false;    // busy
    p->command = p->command | START;
    return true;
}

bool run(Disk &d, uint8_t command, uint64_t sector, uint32_t count, bool writing) {
    volatile Port *p = d.port;
    if (!wait_until([&] { return !(p->task_file & 0x88); }, 5000)) return false;
    uint32_t bytes = command == 0xEC ? SECTOR : count * SECTOR;
    volatile uint8_t *c = d.shared->command;
    for (int i = 0; i < 20; i++) c[i] = 0;
    c[0] = 0x27;                    // a command from us to the disk
    c[1] = 0x80;
    c[2] = command;
    c[4] = static_cast<uint8_t>(sector);
    c[5] = static_cast<uint8_t>(sector >> 8);
    c[6] = static_cast<uint8_t>(sector >> 16);
    c[7] = 0x40;                    // count in sectors, not cylinders
    c[8] = static_cast<uint8_t>(sector >> 24);
    c[9] = static_cast<uint8_t>(sector >> 32);
    c[10] = static_cast<uint8_t>(sector >> 40);
    c[12] = static_cast<uint8_t>(count);
    c[13] = static_cast<uint8_t>(count >> 8);
    d.shared->data_address = static_cast<uint32_t>(buffer_address);
    d.shared->data_address_high = static_cast<uint32_t>(buffer_address >> 32);
    d.shared->data_bytes = bytes ? bytes - 1 : 0;
    d.shared->header[0] = 5 | (writing ? 1u << 6 : 0) | (bytes ? 1u << 16 : 0);     // 5: the command's length
    d.shared->header[1] = 0;
    p->interrupts = ~0u;
    __asm__ volatile ("" : : : "memory");       // everything above has to be in memory by now
    p->issue = 1;
    constexpr uint32_t FAILED = 1u << 30;
    bool finished = wait_until([&] { return !(p->issue & 1) || p->interrupts & FAILED; }, 10000);
    __asm__ volatile ("" : : : "memory");
    if (finished && !(p->interrupts & FAILED) && !(p->task_file & 1)) return true;
    if (stop(p)) start(p);          // or it would refuse everything from now on
    return false;
}

void find_disks() {
    registers->control = registers->control | 1u << 31;     // AHCI mode
    for (int i = 0; i < MAX_PORTS && disk_count < MAX_DISKS; i++) {
        if (!(registers->ports >> i & 1)) continue;
        volatile Port *p = &registers->port[i];
        // Always stop it: the firmware, or a crashed copy of us, may have left it running.
        if (!stop(p)) continue;
        p->interrupt_enable = 0;                            // we ask instead
        p->command = p->command | SPIN_UP | POWER_UP;
        if (!wait_until([&] { return (p->status & 15) == 3; }, 20)) continue;       // nothing plugged in
        Disk &d = disks[disk_count];
        d = {p, shared + disk_count, shared_address + static_cast<uint64_t>(disk_count) * sizeof(Shared), 0};
        uint64_t received = d.address + offsetof(Shared, received), command = d.address + offsetof(Shared, command);
        p->list = static_cast<uint32_t>(d.address);
        p->list_high = static_cast<uint32_t>(d.address >> 32);
        p->received = static_cast<uint32_t>(received);
        p->received_high = static_cast<uint32_t>(received >> 32);
        d.shared->header[2] = static_cast<uint32_t>(command);
        d.shared->header[3] = static_cast<uint32_t>(command >> 32);
        if (!start(p)) { stop(p); continue; }
        if (p->signature != 0x101 || !run(d, 0xEC, 0, 0, false)) { stop(p); continue; }     // e.g. a CD drive
        auto *about = reinterpret_cast<uint16_t *>(buffer);
        if (!(about[83] & 1 << 10)) { stop(p); continue; }  // too old for the commands we use
        memcpy(&d.sectors, about + 100, 8);
        disk_count++;
    }
}

bool from_fat32(int pid) {
    static int64_t known;
    if (pid != known) known = lookup_service("fat32");
    return pid == known;
}

int64_t handle(Message &m) {
    if (!from_fat32(m.from)) return E_DENIED;
    if (m.type == MSG_DISK_OPEN) return syscall(SYS_SHM_SHARE, static_cast<uint64_t>(buffer_id), static_cast<uint64_t>(m.from)) ? int64_t{E_INVALID} : buffer_id;
    if (m.a[0] < 0 || m.a[0] >= disk_count) return E_NO_DISK;
    Disk &d = disks[m.a[0]];
    auto sector = static_cast<uint64_t>(m.a[1]), count = static_cast<uint64_t>(m.a[2]);
    switch (m.type) {
    case MSG_DISK_SIZE: return static_cast<int64_t>(d.sectors);
    case MSG_DISK_FLUSH: return run(d, 0xEA, 0, 0, false) ? 0 : int64_t{E_DISK};
    case MSG_DISK_READ:
    case MSG_DISK_WRITE:
        if (!count || count > BUFFER / SECTOR || sector >= d.sectors || count > d.sectors - sector) return E_INVALID;
        return run(d, m.type == MSG_DISK_READ ? 0x25 : 0x35, sector, static_cast<uint32_t>(count), m.type == MSG_DISK_WRITE)
            ? 0 : int64_t{E_DISK};
    default: return E_INVALID;
    }
}

}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    uint64_t address = 0;
    for (const char *s = argv[1]; *s; s++) address = address * 10 + static_cast<uint64_t>(*s - '0');
    int64_t mapped = syscall(SYS_MAP_PHYS, address, 4096, MAP_REGISTERS);
    if (mapped < 0) return 1;
    registers = reinterpret_cast<volatile Registers *>(mapped);
    if (syscall(SYS_SHM_CREATE, sizeof(Shared) * MAX_DISKS, as_arg(&shared)) < 0) return 1;
    buffer_id = syscall(SYS_SHM_CREATE, BUFFER, as_arg(&buffer));
    if (buffer_id < 0) return 1;
    int64_t a = syscall(SYS_PHYSICAL, as_arg(shared)), b = syscall(SYS_PHYSICAL, as_arg(buffer));
    if (a < 0 || b < 0) return 1;
    shared_address = static_cast<uint64_t>(a);
    buffer_address = static_cast<uint64_t>(b);
    if (!(registers->capabilities >> 31) && (shared_address | buffer_address) >> 32) return 1;  // it can't reach that far
    find_disks();
    for (;;) {
        Message m;
        if (sys_recv(ANYONE, &m) || m.type == MSG_NOTIFY) continue;
        m.a[0] = handle(m);
        m.size = 0;
        sys_reply(m.from, &m);
    }
}
