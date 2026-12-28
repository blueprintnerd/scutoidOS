#include "task.h"
#include "klib.h"
#include "panic.h"

SystemInfo system_info;

namespace {

// ---- messages ------------------------------------------------------------------
//
// Nothing is queued: a sender waits until the receiver takes its message, so the
// kernel never has to store more than one per process.

uint64_t send_counter;

bool will_accept(Task *t, Task *from) {
    return t->state == RECEIVING && (t->peer == ANYONE || t->peer == from->pid);
}

void deliver(Task *to, Task *from) {
    to->message = from->message;
    to->message.from = from->pid;
}

int64_t send(int64_t pid, uint64_t user_message, bool calling) {
    if (!copy_in(&current->message, user_message, sizeof(Message))) return E_INVALID;
    if (current->message.size < 0 || current->message.size > static_cast<int32_t>(sizeof current->message.data)) return E_INVALID;
    Task *to = find_task(pid);
    if (!to || to->state == ZOMBIE) return E_DEAD;
    if (to == current) return E_INVALID;
    current->peer = pid;
    current->deadline = 0;
    if (will_accept(to, current)) {
        deliver(to, current);
        wake(to, 0);
        if (!calling) return 0;
        current->state = RECEIVING;
    } else {
        current->state = SENDING;
        current->calling = calling;
        current->send_order = send_counter++;
    }
    schedule();
    if (calling && current->result == 0 && !copy_out(user_message, &current->message, sizeof(Message))) return E_INVALID;
    return current->result;
}

int64_t receive(int64_t from, uint64_t user_message, int64_t timeout_ms) {
    if (from == ANYONE && current->pending) {
        current->state = RECEIVING;     // so notify() fills in the message
        current->peer = ANYONE;
        notify(current, 0);
        return copy_out(user_message, &current->message, sizeof(Message)) ? 0 : int64_t{E_INVALID};
    }
    if (from != ANYONE) {
        Task *t = find_task(from);
        if (!t || t->state == ZOMBIE) return E_DEAD;
    }
    Task *best = nullptr;
    for (Task &t : tasks)
        if (t.state == SENDING && t.peer == current->pid && (from == ANYONE || t.pid == from)
            && (!best || t.send_order < best->send_order)) best = &t;
    if (best) {
        deliver(current, best);
        if (best->calling) best->state = RECEIVING;     // its peer is already us
        else wake(best, 0);
    } else {
        if (timeout_ms == 0) return E_TIMEOUT;
        current->state = RECEIVING;
        current->peer = from;
        current->deadline = timeout_ms < 0 ? 0 : clock_ms() + static_cast<uint64_t>(timeout_ms);
        schedule();
        if (current->result) return current->result;
    }
    return copy_out(user_message, &current->message, sizeof(Message)) ? 0 : int64_t{E_INVALID};
}

int64_t reply(int64_t pid, uint64_t user_message) {
    Task *to = find_task(pid);
    if (!to || to->state == ZOMBIE) return E_DEAD;
    if (!will_accept(to, current)) return E_BUSY;
    if (!copy_in(&current->message, user_message, sizeof(Message))) return E_INVALID;
    deliver(to, current);
    wake(to, 0);
    return 0;
}

// ---- shared memory -----------------------------------------------------------------

struct Shared {
    int id;                 // 0: unused
    uint64_t phys, pages;
    int maps;
    int allowed;            // the one process, besides the creator, that may map it
    bool pinned;            // hardware knows where it is
};
constexpr int MAX_SHARED = 128;
Shared shared[MAX_SHARED];
int next_shared_id = 1;

struct Mapping { int pid, id; uint64_t address; };
Mapping mappings[MAX_SHARED * 2];

Shared *find_shared(int64_t id) {
    for (Shared &s : shared) if (s.id && s.id == id) return &s;
    return nullptr;
}

int64_t map_shared(Shared *s, uint64_t *address) {
    Mapping *m = nullptr;
    for (Mapping &x : mappings) if (!x.pid) { m = &x; break; }
    if (!m) return E_NO_MEMORY;
    uint64_t base = current->next_shared;
    for (uint64_t i = 0; i < s->pages; i++)
        if (!vmm_map(current->space, base + i * PAGE, s->phys + i * PAGE, MAP_WRITE | MAP_BORROWED)) {
            while (i--) vmm_unmap(current->space, base + i * PAGE);
            return E_NO_MEMORY;
        }
    current->next_shared += (s->pages + 1) * PAGE;      // with a gap after it
    *m = {current->pid, s->id, base};
    s->maps++;
    *address = base;
    return 0;
}

void drop(Mapping *m) {
    Shared *s = find_shared(m->id);
    if (--s->maps == 0) {
        // If a driver crashes, its hardware may not have finished writing. Giving that
        // memory to someone else could wreck anything, so lose a little instead.
        if (!s->pinned) pmm_free(s->phys, s->pages);
        s->id = 0;
    }
    m->pid = 0;
}

int64_t shared_create(uint64_t length, uint64_t user_address) {
    if (!length || length > 1ull << 30) return E_INVALID;
    Shared *s = nullptr;
    for (Shared &x : shared) if (!x.id) { s = &x; break; }
    if (!s) return E_NO_MEMORY;
    uint64_t pages = (length + PAGE - 1) / PAGE, phys = pmm_alloc(pages);
    if (!phys) return E_NO_MEMORY;
    *s = {next_shared_id++, phys, pages, 0, 0, false};
    uint64_t address;
    int64_t r = map_shared(s, &address);
    if (r < 0) { pmm_free(phys, pages); s->id = 0; return r; }
    return copy_out(user_address, &address, 8) ? s->id : int64_t{E_INVALID};
}

bool has_mapped(int id) {
    for (Mapping &m : mappings) if (m.pid == current->pid && m.id == id) return true;
    return false;
}

// ---- the rest ------------------------------------------------------------------------

int64_t spawn(uint64_t user_name, uint64_t user_args, uint64_t length) {
    char name[16] = {};
    for (size_t i = 0; i + 1 < sizeof name; i++) {
        if (!copy_in(&name[i], user_name + i, 1)) return E_INVALID;
        if (!name[i]) break;
    }
    static char args[ARGS_MAX];         // fine as a static: the kernel is never interrupted by itself
    if (length > ARGS_MAX || !copy_in(args, user_args, length)) return E_INVALID;
    return task_spawn(name, args, length, current->pid);
}

int64_t grant(int64_t pid, uint64_t what, uint64_t a, uint64_t b) {
    if (current->pid != INIT_PID) return E_DENIED;
    Task *t = find_task(pid);
    if (!t || t->state == ZOMBIE) return E_DEAD;
    switch (what) {
    case GRANT_PORTS:
        if (t->port_ranges == sizeof t->ports / sizeof t->ports[0] || a > b || b > 0xFFFF) return E_INVALID;
        t->ports[t->port_ranges++] = {static_cast<uint32_t>(a), static_cast<uint32_t>(b)};
        if (t == current) cpu_allow_ports(static_cast<uint32_t>(a), static_cast<uint32_t>(b), true);
        break;
    case GRANT_IRQ:
        if (a == 0 || a == 2 || a > 15) return E_INVALID;
        t->irqs |= 1u << a;
        irq_enable(static_cast<int>(a), true);
        break;
    case GRANT_MEMORY:
        t->phys_base = a;
        t->phys_length = b;
        break;
    case GRANT_DMA: t->dma = true; break;
    case GRANT_KILL: t->may_kill = true; break;
    default: return E_INVALID;
    }
    if (t != current) t->driver = true;
    return 0;
}

int64_t map_physical(uint64_t base, uint64_t length, uint64_t kind) {
    if (base % PAGE || !length || base < current->phys_base || length > current->phys_length
        || base - current->phys_base > current->phys_length - length) return E_DENIED;
    uint64_t address = current->next_shared, pages = (length + PAGE - 1) / PAGE;
    for (uint64_t i = 0; i < pages; i++)
        if (!vmm_map(current->space, address + i * PAGE, base + i * PAGE,
                     MAP_WRITE | MAP_BORROWED | (kind == MAP_REGISTERS ? MAP_UNCACHED : MAP_COMBINE))) return E_NO_MEMORY;
    current->next_shared += (pages + 1) * PAGE;
    return static_cast<int64_t>(address);
}

}

void shared_release(Task *t) {
    for (Mapping &m : mappings) if (m.pid == t->pid) drop(&m);
}

int64_t system_call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    auto pid = static_cast<int64_t>(a);
    switch (number) {
    case SYS_EXIT:
        task_end(current, static_cast<int32_t>(a), -1, 0, 0);
        schedule();
        panic("a dead process ran");
    case SYS_SEND: return send(pid, b, false);
    case SYS_CALL: return send(pid, b, true);
    case SYS_RECV: return receive(pid, b, static_cast<int64_t>(c));
    case SYS_REPLY: return reply(pid, b);
    case SYS_NOTIFY: {
        Task *t = find_task(pid);
        if (!t || t->state == ZOMBIE) return E_DEAD;
        if (b & ~uint64_t{N_INTERRUPT}) return E_DENIED;        // the others only come from the kernel
        notify(t, static_cast<uint32_t>(b));
        return 0;
    }
    case SYS_PENDING: {
        uint32_t bits = current->pending & static_cast<uint32_t>(a);
        current->pending &= ~bits;
        return bits;
    }
    case SYS_SPAWN: return spawn(a, b, c);
    case SYS_START: {
        Task *t = find_task(pid);
        if (!t || t->parent != current->pid || t->state != SUSPENDED) return E_DENIED;
        wake(t, 0);
        return 0;
    }
    case SYS_KILL: {
        Task *t = find_task(pid);
        if (!t || t->state == ZOMBIE) return E_DEAD;
        if (t == current || t->pid == INIT_PID || (t->parent != current->pid && current->pid != INIT_PID && !current->may_kill)) return E_DENIED;
        task_end(t, 0, Exit::KILLED, 0, 0);
        return 0;
    }
    case SYS_WATCH: {
        Task *t = find_task(pid);
        if (!t || t->state == ZOMBIE) return E_DEAD;
        if (t == current) return E_INVALID;
        t->watchers |= 1ull << (current - tasks);
        return 0;
    }
    case SYS_WAIT:
        for (Task &t : tasks)
            if (t.state == ZOMBIE && t.parent == current->pid) {
                if (!copy_out(a, &t.exit, sizeof t.exit)) return E_INVALID;
                task_reap(&t);
                return t.pid;
            }
        return 0;
    case SYS_GRANT: return grant(pid, b, c, d);
    case SYS_MAP_PHYS: return map_physical(a, b, c);
    case SYS_SHM_CREATE: return shared_create(a, b);
    case SYS_SHM_SHARE: {
        Shared *s = find_shared(pid);
        if (!s || !has_mapped(s->id)) return E_DENIED;
        s->allowed = static_cast<int>(b);
        return 0;
    }
    case SYS_SHM_MAP: {
        Shared *s = find_shared(pid);
        if (!s || s->allowed != current->pid) return E_DENIED;
        uint64_t address, length = s->pages * PAGE;
        if (b && !copy_out(b, &length, sizeof length)) return E_INVALID;
        int64_t r = map_shared(s, &address);
        return r < 0 ? r : static_cast<int64_t>(address);
    }
    case SYS_SHM_UNMAP:
        for (Mapping &m : mappings)
            if (m.pid == current->pid && m.address == a) {
                Shared *s = find_shared(m.id);
                for (uint64_t i = 0; i < s->pages; i++) vmm_unmap(current->space, a + i * PAGE);
                // Use the same addresses again where possible, so page tables don't pile up.
                if (a + (s->pages + 1) * PAGE == current->next_shared) current->next_shared = a;
                drop(&m);
                return 0;
            }
        return E_INVALID;
    case SYS_INFO: {
        SystemInfo info = system_info;
        info.uptime_ms = clock_ms();
        info.memory_installed = pmm_installed_pages() * PAGE;
        info.memory_total = pmm_total_pages() * PAGE;
        info.memory_free = pmm_free_pages() * PAGE;
        info.pid = current->pid;
        return copy_out(a, &info, sizeof info) ? 0 : int64_t{E_INVALID};
    }
    case SYS_TASKS: {
        uint64_t n = 0;
        for (Task &t : tasks) {
            if (t.state == FREE || n >= b) continue;
            TaskInfo info = {};
            info.pid = t.pid;
            info.parent = t.parent;
            memcpy(info.name, t.name, sizeof info.name);
            memcpy(info.first, t.first, sizeof info.first);
            info.state = t.state == READY ? 'r' : t.state == ZOMBIE ? 'z' : t.state == SUSPENDED ? 's' : 'w';
            info.memory = t.pages * PAGE;
            info.cpu_ms = t.cpu_ms;
            if (!copy_out(a + n++ * sizeof info, &info, sizeof info)) return E_INVALID;
        }
        return static_cast<int64_t>(n);
    }
    case SYS_PHYSICAL:
        if (!current->dma) return E_DENIED;
        for (Mapping &m : mappings) {
            if (m.pid != current->pid || a < m.address) continue;
            Shared *s = find_shared(m.id);
            if (a - m.address >= s->pages * PAGE) continue;
            s->pinned = true;
            return static_cast<int64_t>(s->phys + (a - m.address));
        }
        return E_INVALID;
    default: return E_INVALID;
    }
}

// Everything that enters the kernel arrives here, from entry.S.
extern "C" void interrupt(Frame *f) {
    bool from_user = f->cs & 3;
    if (f->vector == 0x80) {
        f->rax = static_cast<uint64_t>(system_call(f->rax, f->rdi, f->rsi, f->rdx, f->r10));
    } else if (f->vector == 32) {
        irq_done(0);
        timer_tick();
    } else if (f->vector > 32 && f->vector < 48) {
        int line = static_cast<int>(f->vector) - 32;
        if (line != 7 && line != 15) irq_done(line);        // 7 and 15 are only ever spurious here
        // The driver does the actual work, outside the kernel.
        for (Task &t : tasks)
            if (t.state != FREE && t.state != ZOMBIE && t.irqs & 1u << line) notify(&t, static_cast<uint32_t>(N_IRQ) << line);
    } else if (f->vector < 32) {
        uint64_t address = 0;
        if (f->vector == 14) __asm__ volatile ("mov %%cr2, %0" : "=r"(address));
        if (!from_user || f->vector == 2 || f->vector == 8 || f->vector == 18)
            panic("%s (%lu)\nrip=%lx rsp=%lx error=%lx address=%lx\naddr2line -e kernel/bin/scone %lx",
                  fault_name(f->vector), f->vector, f->rip, f->rsp, f->error, address, f->rip);
        // Bit 0 of the error is set when a page was there but the access wasn't allowed.
        if (f->vector == 14 && !(f->error & 1) && fault_in(current, address)) return;
        bool memory = f->vector == 14 && !(f->error & 1) && pmm_free_pages() < 8;
        task_end(current, 0, memory ? int32_t{Exit::OUT_OF_MEMORY} : static_cast<int32_t>(f->vector), f->rip, address);
        schedule();
    }
    if (from_user && need_schedule) schedule();
}
