#include "io.h"
#include "scone.h"
#include "sys.h"

// Driver for SATA disks, through an AHCI controller, and for older IDE ones, which
// many virtual machines have. init finds the controllers and lets us use them.
// argv[1] is the address of the AHCI one's registers, or 0. argv[2] is empty if
// there's no IDE one, and otherwise its first DMA port, or 0.
//
// The controllers copy to and from memory by itself (DMA). They only know real
// addresses, so SYS_PHYSICAL tells us where our memory really is. Only the fat32
// server may use the disk: anyone else could read or wreck everybody's files.

namespace {

constexpr int MAX_PORTS = 30, MAX_DISKS = 8;        // ports that fit in one page of registers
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
    volatile uint32_t pieces[4];                // IDE only: two places for data, and their lengths
};

volatile Registers *registers;
Shared *shared;
uint8_t *buffer;
uint64_t shared_address, buffer_address;
int64_t buffer_id;

struct Disk {
    uint64_t sectors;
    volatile Port *port; Shared *shared; uint64_t address;      // SATA. No port means it's IDE:
    uint16_t io, dma;               // its first I/O port, and the first for DMA, or 0
    bool second, big;               // the second disk on its cable? does it know 48-bit sector numbers?
} disks[MAX_DISKS];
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

bool run_sata(Disk &d, uint8_t command, uint64_t sector, uint32_t count, bool writing) {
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

// ---- IDE ----
// It can use DMA too. If that doesn't work we copy the data ourselves, through an
// I/O port, which is very slow in a virtual machine.

enum : uint8_t { ERROR = 1, WANTS_DATA = 8, FAULT = 32, BUSY = 128 };

uint8_t ide_status(uint16_t io) { return inb(static_cast<uint16_t>(io + 0x206)); }

bool ide_ready(uint16_t io, bool data) {
    for (int i = 0; i < 4; i++) ide_status(io);         // it takes a moment to say it's busy
    if (!wait_until([&] { return !(ide_status(io) & BUSY); }, 10000)) return false;
    uint8_t status = ide_status(io);
    return !(status & (ERROR | FAULT)) && (!data || status & WANTS_DATA);
}

void ide_choose(const Disk &d, uint8_t more = 0) {
    outb(static_cast<uint16_t>(d.io + 0x206), 2);       // no interrupts: we ask
    outb(static_cast<uint16_t>(d.io + 6), static_cast<uint8_t>(0xE0 | (d.second ? 16 : 0) | more));
    for (int i = 0; i < 4; i++) ide_status(d.io);       // time to change over
}

// Both disks on the cable forget what they were doing.
bool ide_reset(uint16_t io) {
    auto control = static_cast<uint16_t>(io + 0x206);
    outb(control, 6);
    for (int i = 0; i < 50; i++) ide_status(io);
    outb(control, 2);
    for (int i = 0; i < 50; i++) ide_status(io);
    return wait_until([&] { return !(ide_status(io) & BUSY); }, 5000);
}

// Tells it which sectors, and what to do with them.
bool ide_command(const Disk &d, uint8_t command, uint64_t sector, uint32_t count) {
    auto port = [&](int n, uint64_t value) { outb(static_cast<uint16_t>(d.io + n), static_cast<uint8_t>(value)); };
    ide_choose(d, d.big ? 0 : sector >> 24 & 15);
    if (ide_status(d.io) & (BUSY | WANTS_DATA)) return false;
    if (d.big) {
        port(2, count >> 8);
        for (int i = 0; i < 3; i++) port(3 + i, sector >> (24 + 8 * i));
    }
    port(2, count);
    for (int i = 0; i < 3; i++) port(3 + i, sector >> 8 * i);
    port(7, command);
    return true;
}

bool ide_dma(Disk &d, uint64_t sector, uint32_t count, bool writing) {
    // One place for data can't cross a multiple of 64 KB, so there may have to be two.
    auto at = static_cast<uint32_t>(buffer_address);
    uint32_t bytes = count * SECTOR, first = 0x10000 - (at & 0xFFFF);
    if (first > bytes) first = bytes;
    volatile uint32_t *p = d.shared->pieces;
    constexpr uint32_t LAST = 1u << 31;
    p[0] = at;
    p[1] = (first & 0xFFFF) | (first == bytes ? LAST : 0);      // a length of 0 means 64 KB
    p[2] = at + first;
    p[3] = (bytes - first) | LAST;
    auto status = static_cast<uint16_t>(d.dma + 2);
    uint8_t direction = writing ? 0 : 8;
    outb(d.dma, direction);
    outl(static_cast<uint16_t>(d.dma + 4), static_cast<uint32_t>(d.address + offsetof(Shared, pieces)));
    outb(status, static_cast<uint8_t>(inb(status) | 6));        // forget the last time
    __asm__ volatile ("" : : : "memory");                       // everything above has to be in memory by now
    uint8_t command = d.big ? (writing ? 0x35 : 0x25) : writing ? 0xCA : 0xC8;
    bool ok = ide_command(d, command, sector, count);
    if (ok) {
        outb(d.dma, direction | 1);
        ok = wait_until([&] { return !(inb(status) & 1) || (ide_status(d.io) & (BUSY | ERROR)) == ERROR; }, 10000);
    }
    outb(d.dma, direction);
    __asm__ volatile ("" : : : "memory");
    return ok && ide_ready(d.io, false) && !(inb(status) & 2);
}

bool try_ide(Disk &d, uint8_t command, uint64_t sector, uint32_t count, bool writing) {
    if (!ide_command(d, command, sector, count)) return false;
    uint8_t *data = buffer;
    for (uint32_t i = 0; i < count; i++) {
        if (!ide_ready(d.io, true)) return false;
        uint64_t words = SECTOR / 2;
        if (writing) __asm__ volatile ("rep outsw" : "+S"(data), "+c"(words) : "d"(d.io) : "memory");
        else __asm__ volatile ("rep insw" : "+D"(data), "+c"(words) : "d"(d.io) : "memory");
    }
    return ide_ready(d.io, false);
}

bool run_ide(Disk &d, uint8_t command, uint64_t sector, uint32_t count, bool writing) {
    if (try_ide(d, command, sector, count, writing)) return true;
    ide_reset(d.io);                // or it might refuse everything from now on
    return false;
}

void find_ide_disks(uint16_t dma) {
    for (int i = 0; i < 4 && disk_count < MAX_DISKS; i++) {
        Disk &d = disks[disk_count];
        d = {};
        d.io = i < 2 ? 0x1F0 : 0x170;
        d.second = i & 1;
        d.shared = shared + disk_count;
        d.address = shared_address + static_cast<uint64_t>(disk_count) * sizeof(Shared);
        // A crashed copy of us may have left it halfway through something.
        if (!d.second && (ide_status(d.io) == 0xFF || !ide_reset(d.io))) { i++; continue; }     // no cable
        ide_choose(d);
        uint8_t status = ide_status(d.io);
        if (!status || status == 0xFF) continue;        // nothing plugged in
        if (!run_ide(d, 0xEC, 0, 1, false)) continue;   // e.g. a CD drive
        auto *about = reinterpret_cast<uint16_t *>(buffer);
        if (about[0] >> 15 || !(about[49] & 1 << 9)) continue;      // too old to count in sectors
        d.big = about[83] & 1 << 10;
        memcpy(&d.sectors, about + (d.big ? 100 : 60), d.big ? 8 : 4);
        if (dma && about[49] & 1 << 8) d.dma = static_cast<uint16_t>(dma + (i < 2 ? 0 : 8));
        if (d.sectors) disk_count++;
    }
}

// ---- either kind ----

bool transfer(Disk &d, uint64_t sector, uint32_t count, bool writing) {
    if (d.port) return run_sata(d, writing ? 0x35 : 0x25, sector, count, writing);
    if (d.dma) {
        if (ide_dma(d, sector, count, writing)) return true;
        ide_reset(d.io);
        d.dma = 0;                  // from now on, the slow way
    }
    if (d.big) return run_ide(d, writing ? 0x34 : 0x24, sector, count, writing);
    return run_ide(d, writing ? 0x30 : 0x20, sector, count, writing);
}

bool flush(Disk &d) {
    if (d.port) return run_sata(d, 0xEA, 0, 0, false);
    return run_ide(d, d.big ? 0xEA : 0xE7, 0, 0, false);
}

void find_sata_disks() {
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
        d = {0, p, shared + disk_count, shared_address + static_cast<uint64_t>(disk_count) * sizeof(Shared), 0, 0, false, true};
        uint64_t received = d.address + offsetof(Shared, received), command = d.address + offsetof(Shared, command);
        p->list = static_cast<uint32_t>(d.address);
        p->list_high = static_cast<uint32_t>(d.address >> 32);
        p->received = static_cast<uint32_t>(received);
        p->received_high = static_cast<uint32_t>(received >> 32);
        d.shared->header[2] = static_cast<uint32_t>(command);
        d.shared->header[3] = static_cast<uint32_t>(command >> 32);
        if (!start(p)) { stop(p); continue; }
        if (p->signature != 0x101 || !run_sata(d, 0xEC, 0, 0, false)) { stop(p); continue; }     // e.g. a CD drive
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
    case MSG_DISK_FLUSH: return flush(d) ? 0 : int64_t{E_DISK};
    case MSG_DISK_READ:
    case MSG_DISK_WRITE:
        if (!count || count > BUFFER / SECTOR || sector >= d.sectors || count > d.sectors - sector) return E_INVALID;
        return transfer(d, sector, static_cast<uint32_t>(count), m.type == MSG_DISK_WRITE) ? 0 : int64_t{E_DISK};
    default: return E_INVALID;
    }
}

// Finds out where our memory really is, for DMA.
bool find_addresses() {
    if (syscall(SYS_SHM_CREATE, sizeof(Shared) * MAX_DISKS, as_arg(&shared)) < 0) return false;
    int64_t a = syscall(SYS_PHYSICAL, as_arg(shared)), b = syscall(SYS_PHYSICAL, as_arg(buffer));
    if (a < 0 || b < 0) return false;
    shared_address = static_cast<uint64_t>(a);
    buffer_address = static_cast<uint64_t>(b);
    return true;
}

bool past_4gb() { return (shared_address | buffer_address) >> 32; }     // older controllers can't reach that far

bool start_sata(uint64_t address) {
    int64_t mapped = syscall(SYS_MAP_PHYS, address, 4096, MAP_REGISTERS);
    if (mapped < 0) return false;
    registers = reinterpret_cast<volatile Registers *>(mapped);
    return registers->capabilities >> 31 || !past_4gb();
}

uint64_t to_number(const char *s) {
    uint64_t n = 0;
    while (*s) n = n * 10 + static_cast<uint64_t>(*s++ - '0');
    return n;
}

}

int main(int argc, char **argv) {
    if (argc < 3) return 1;
    uint64_t sata = to_number(argv[1]), dma = to_number(argv[2]);
    buffer_id = syscall(SYS_SHM_CREATE, BUFFER, as_arg(&buffer));
    if (buffer_id < 0) return 1;
    if ((sata || dma) && !find_addresses()) return 1;
    if (sata && start_sata(sata)) find_sata_disks();
    if (*argv[2]) find_ide_disks(past_4gb() ? 0 : static_cast<uint16_t>(dma));
    for (;;) {
        Message m;
        if (sys_recv(ANYONE, &m) || m.type == MSG_NOTIFY) continue;
        m.a[0] = handle(m);
        m.size = 0;
        sys_reply(m.from, &m);
    }
}
