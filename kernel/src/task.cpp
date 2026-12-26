#include "task.h"
#include "klib.h"
#include "panic.h"

Task tasks[MAX_TASKS];
Task *current;
bool need_schedule;

extern "C" void switch_stack(uint64_t *save, uint64_t load);
extern "C" const char return_to_user[];

namespace {

constexpr uint64_t KERNEL_STACK_PAGES = 4;
int next_pid = INIT_PID;
int last_run;
volatile limine_module_response *modules;

struct [[gnu::packed]] ElfHeader {
    uint8_t magic[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum;
};
struct [[gnu::packed]] ElfSegment {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
};

limine_file *find_module(const char *name) {
    for (uint64_t i = 0; modules && i < modules->module_count; i++) {
        const char *path = modules->modules[i]->path, *base = path;
        for (const char *p = path; *p; p++) if (*p == '/') base = p + 1;
        if (!strcmp(base, name)) return modules->modules[i];
    }
    return nullptr;
}

bool add_page(Task *t, uint64_t virt, uint64_t flags, uint64_t *phys) {
    *phys = pmm_alloc();
    if (!*phys) return false;
    if (!vmm_map(t->space, virt, *phys, flags)) { pmm_free(*phys); return false; }
    t->pages++;
    return true;
}

// Copy the program's segments into its address space. Returns the entry point, or 0.
uint64_t load_elf(Task *t, limine_file *file) {
    auto *bytes = static_cast<const char *>(file->address);
    auto *h = reinterpret_cast<const ElfHeader *>(bytes);
    if (file->size < sizeof *h || memcmp(h->magic, "\x7f" "ELF\x02\x01", 6) || h->machine != 62) return 0;
    if (h->phoff > file->size || uint64_t{h->phnum} * sizeof(ElfSegment) > file->size - h->phoff) return 0;
    auto *s = reinterpret_cast<const ElfSegment *>(bytes + h->phoff);
    for (int i = 0; i < h->phnum; i++, s++) {
        if (s->type != 1 || !s->memsz) continue;
        if (s->filesz > s->memsz || s->offset > file->size || s->filesz > file->size - s->offset) return 0;
        if (s->vaddr % PAGE || s->vaddr < PAGE || s->vaddr >= USER_HEAP || s->memsz > USER_HEAP - s->vaddr) return 0;
        uint64_t flags = (s->flags & 2 ? uint64_t{MAP_WRITE} : 0) | (s->flags & 1 ? uint64_t{MAP_EXECUTE} : 0);
        for (uint64_t at = 0; at < s->memsz; at += PAGE) {
            uint64_t phys;
            if (vmm_lookup(t->space, s->vaddr + at, false) || !add_page(t, s->vaddr + at, flags, &phys)) return 0;
            if (at < s->filesz) {
                uint64_t n = s->filesz - at < PAGE ? s->filesz - at : PAGE;
                memcpy(phys_to_virt(phys), bytes + s->offset + at, n);
            }
        }
    }
    return h->entry;
}

void set_ports(Task *t, bool allow) {
    for (int i = 0; i < t->port_ranges; i++) cpu_allow_ports(t->ports[i].first, t->ports[i].last, allow);
}

// Drivers first, then everyone else in turn.
Task *pick() {
    for (int driver = 1; driver >= 0; driver--)
        for (int i = 1; i <= MAX_TASKS; i++) {
            Task *t = &tasks[(last_run + i) % MAX_TASKS];
            if (t->state == READY && t->driver == driver) return t;
        }
    return nullptr;
}

}

void modules_init(volatile limine_module_response *m) { modules = m; }

Task *find_task(int64_t pid) {
    for (Task &t : tasks) if (t.state != FREE && t.pid == pid) return &t;
    return nullptr;
}

int64_t task_spawn(const char *name, const char *args, size_t length, int parent) {
    limine_file *file = find_module(name);
    if (!file) return E_INVALID;
    Task *t = nullptr;
    for (Task &x : tasks) if (x.state == FREE) { t = &x; break; }
    if (!t) return E_NO_MEMORY;
    memset(static_cast<void *>(t), 0, sizeof *t);
    t->space = vmm_create();
    t->kernel_stack = pmm_alloc(KERNEL_STACK_PAGES);
    uint64_t args_page = 0;
    uint64_t entry = t->space && t->kernel_stack ? load_elf(t, file) : 0;
    if (!entry || !add_page(t, USER_ARGS, MAP_WRITE, &args_page)) {
        if (t->space) vmm_destroy(t->space);
        if (t->kernel_stack) pmm_free(t->kernel_stack, KERNEL_STACK_PAGES);
        return E_NO_MEMORY;
    }
    memcpy(phys_to_virt(args_page), args, length);
    ksnprintf(t->name, sizeof t->name, "%s", name);
    for (size_t i = 0; i + 1 < sizeof t->first && i < length && args[i]; i++) t->first[i] = args[i];
    t->pid = next_pid++;
    t->parent = parent;
    t->next_shared = USER_SHARED;

    // A fresh FPU: everything masked, extended precision.
    auto *fcw = reinterpret_cast<uint16_t *>(t->fpu);
    *fcw = 0x037F;
    auto *mxcsr = reinterpret_cast<uint32_t *>(t->fpu + 24);
    *mxcsr = 0x1F80;

    // Lay out the kernel stack as if it had been interrupted at its first instruction.
    auto top = reinterpret_cast<uint64_t>(phys_to_virt(t->kernel_stack)) + KERNEL_STACK_PAGES * PAGE;
    auto *f = reinterpret_cast<Frame *>(top) - 1;
    f->rip = entry;
    f->cs = USER_CS;
    f->ss = USER_DS;
    f->rflags = 0x202;          // interrupts on
    f->rsp = USER_STACK_TOP;
    f->rdi = USER_ARGS;
    f->rsi = length;
    auto *stack = reinterpret_cast<uint64_t *>(f);
    *--stack = reinterpret_cast<uint64_t>(return_to_user);
    stack -= 6;                 // the registers switch_stack pops
    t->saved_rsp = reinterpret_cast<uint64_t>(stack);
    t->state = SUSPENDED;
    return t->pid;
}

void wake(Task *t, int64_t result) {
    t->state = READY;
    t->deadline = 0;
    t->result = result;
    if (t->driver && current && !current->driver) need_schedule = true;
}

void notify(Task *t, uint32_t bits) {
    if (t->state == ZOMBIE) return;
    t->pending |= bits;
    if (t->state != RECEIVING || t->peer != ANYONE) return;
    t->message.from = KERNEL_PID;
    t->message.type = MSG_NOTIFY;
    t->message.a[0] = t->pending;
    t->message.size = 0;
    t->pending = 0;
    wake(t, 0);
}

void task_end(Task *t, int32_t status, int32_t fault, uint64_t rip, uint64_t address) {
    if (t->pid == INIT_PID) panic("init ended: status %d, fault %d (%s) at %lx, address %lx", status, fault,
                                  fault >= 0 ? fault_name(static_cast<uint64_t>(fault)) : "none", rip, address);
    if (t == current) set_ports(t, false);
    for (int i = 0; i < 16; i++) if (t->irqs & 1u << i) irq_enable(i, false);
    t->exit = {t->pid, status, fault, rip, address};
    t->state = ZOMBIE;
    t->deadline = 0;
    shared_release(t);
    if (t == current) vmm_switch(0);
    vmm_destroy(t->space);
    t->space = 0;
    t->pages = 0;

    uint64_t slot = 1ull << (t - tasks);
    for (int i = 0; i < MAX_TASKS; i++) {
        Task &x = tasks[i];
        x.watchers &= ~slot;                    // whoever gets this slot next didn't ask
        if (x.state == FREE || &x == t) continue;
        if (t->watchers & 1ull << i) notify(&x, N_ENDED);
        // Anyone waiting on it would wait forever.
        if ((x.state == SENDING || x.state == RECEIVING) && x.peer == t->pid) wake(&x, E_DEAD);
        // Its children become init's.
        if (x.parent == t->pid) {
            x.parent = INIT_PID;
            if (x.state == SUSPENDED) task_end(&x, 0, Exit::KILLED, 0, 0);      // nobody could start it now
            else if (x.state == ZOMBIE) notify(find_task(INIT_PID), N_CHILD);
        }
    }
    Task *parent = find_task(t->parent);
    if (!parent || parent->state == ZOMBIE) { t->parent = INIT_PID; parent = find_task(INIT_PID); }
    notify(parent, N_CHILD);
}

void task_reap(Task *t) {
    pmm_free(t->kernel_stack, KERNEL_STACK_PAGES);
    t->state = FREE;
}

void schedule() {
    Task *next;
    // Nothing to do: sleep until an interrupt makes something ready.
    while (!(next = pick())) __asm__ volatile ("sti; hlt; cli");
    need_schedule = false;
    last_run = static_cast<int>(next - tasks);
    if (next == current) return;
    Task *prev = current;
    if (prev && prev->state != ZOMBIE) {
        __asm__ volatile ("fxsave64 %0" : "=m"(prev->fpu));
        set_ports(prev, false);
    }
    current = next;
    __asm__ volatile ("fxrstor64 %0" : : "m"(next->fpu));
    set_ports(next, true);
    cpu_set_kernel_stack(reinterpret_cast<uint64_t>(phys_to_virt(next->kernel_stack)) + KERNEL_STACK_PAGES * PAGE);
    vmm_switch(next->space);
    uint64_t boot_stack;        // we never go back to the stack we booted on
    switch_stack(prev ? &prev->saved_rsp : &boot_stack, next->saved_rsp);
}

void timer_tick() {
    static uint64_t last;
    uint64_t now = clock_ms();
    if (current && current->state == READY) current->cpu_ms += now - last;
    last = now;
    for (Task &t : tasks)
        if (t.state == RECEIVING && t.deadline && now >= t.deadline) wake(&t, E_TIMEOUT);
    need_schedule = true;
}

bool fault_in(Task *t, uint64_t address) {
    bool heap = address >= USER_HEAP && address < USER_HEAP + USER_HEAP_MAX;
    bool stack = address >= USER_STACK_TOP - USER_STACK_MAX && address < USER_STACK_TOP;
    if (!heap && !stack) return false;
    uint64_t page = address & ~(PAGE - 1), phys;
    return !vmm_lookup(t->space, page, false) && add_page(t, page, MAP_WRITE, &phys);
}

static bool copy(uint64_t user, char *kernel, size_t n, bool out) {
    if (user >= USER_END || n > USER_END - user) return false;
    while (n) {
        uint64_t phys = vmm_lookup(current->space, user, out);
        if (!phys && fault_in(current, user)) phys = vmm_lookup(current->space, user, out);
        if (!phys) return false;
        size_t part = PAGE - user % PAGE;
        if (part > n) part = n;
        if (out) memcpy(phys_to_virt(phys), kernel, part);
        else memcpy(kernel, phys_to_virt(phys), part);
        user += part;
        kernel += part;
        n -= part;
    }
    return true;
}

bool copy_in(void *to, uint64_t from, size_t n) { return copy(from, static_cast<char *>(to), n, false); }
bool copy_out(uint64_t to, const void *from, size_t n) {
    return copy(to, static_cast<char *>(const_cast<void *>(from)), n, true);
}
