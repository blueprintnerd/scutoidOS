#include "vmm.h"
#include "klib.h"

namespace {

constexpr uint64_t PRESENT = 1, WRITE = 2, USER = 4, WRITE_THROUGH = 8, CACHE_DISABLE = 16, PAT = 1 << 7, BORROWED = 1 << 9;
constexpr uint64_t NO_EXECUTE = 1ull << 63, ADDRESS = 0x000FFFFFFFFFF000;

AddressSpace kernel_space;
bool have_nx;

uint64_t *table(uint64_t entry) { return static_cast<uint64_t *>(phys_to_virt(entry & ADDRESS)); }

// The last-level entry for an address, creating the tables on the way if asked.
uint64_t *entry_for(AddressSpace as, uint64_t virt, bool create) {
    uint64_t *t = table(as);
    for (int shift = 39; shift > 12; shift -= 9) {
        uint64_t &e = t[virt >> shift & 511];
        if (!(e & PRESENT)) {
            if (!create) return nullptr;
            uint64_t page = pmm_alloc();
            if (!page) return nullptr;
            e = page | PRESENT | WRITE | USER;
        }
        t = table(e);
    }
    return &t[virt >> 12 & 511];
}

void free_level(uint64_t entry, int level) {
    uint64_t *t = table(entry);
    // Of the top table, only the lower half is the process's own.
    for (int i = 0; i < (level == 4 ? 256 : 512); i++) {
        if (!(t[i] & PRESENT)) continue;
        if (level > 1) free_level(t[i], level - 1);
        else if (!(t[i] & BORROWED)) pmm_free(t[i] & ADDRESS);
    }
    pmm_free(entry & ADDRESS);
}

}

void vmm_init() {
    __asm__ volatile ("mov %%cr3, %0" : "=r"(kernel_space));
    kernel_space &= ADDRESS;

    uint32_t a = 0x80000001, b, c = 0, d;
    __asm__ volatile ("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    have_nx = d & 1u << 20;
    if (have_nx) {
        uint32_t lo, hi;
        __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080));
        __asm__ volatile ("wrmsr" : : "a"(lo | 1u << 11), "d"(hi), "c"(0xC0000080));
    }

    // Where the CPU supports it, make it a fault for the kernel to run (SMEP) or
    // directly touch (SMAP) a program's memory. It only ever goes through the hhdm.
    a = 7; c = 0;
    __asm__ volatile ("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    uint64_t cr4;
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    if (b & 1u << 7) cr4 |= 1ull << 20;
    if (b & 1u << 20) cr4 |= 1ull << 21;
    __asm__ volatile ("mov %0, %%cr4" : : "r"(cr4));
}

AddressSpace vmm_create() {
    uint64_t page = pmm_alloc();
    if (page) memcpy(table(page) + 256, table(kernel_space) + 256, 256 * 8);
    return page;
}

void vmm_destroy(AddressSpace as) { free_level(as, 4); }

void vmm_switch(AddressSpace as) {
    __asm__ volatile ("mov %0, %%cr3" : : "r"(as ? as : kernel_space) : "memory");
}

bool vmm_map(AddressSpace as, uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t *e = entry_for(as, virt, true);
    if (!e) return false;
    uint64_t v = phys | PRESENT | USER;
    if (flags & MAP_WRITE) v |= WRITE;
    if (!(flags & MAP_EXECUTE) && have_nx) v |= NO_EXECUTE;
    if (flags & MAP_COMBINE) v |= PAT | WRITE_THROUGH;      // the slot Limine sets to write-combining
    if (flags & MAP_UNCACHED) v |= CACHE_DISABLE | WRITE_THROUGH;
    if (flags & MAP_BORROWED) v |= BORROWED;
    *e = v;
    return true;
}

void vmm_unmap(AddressSpace as, uint64_t virt) {
    uint64_t *e = entry_for(as, virt, false);
    if (e) *e = 0;
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
}

uint64_t vmm_lookup(AddressSpace as, uint64_t virt, bool write) {
    uint64_t *e = entry_for(as, virt, false);
    if (!e || !(*e & PRESENT) || (write && !(*e & WRITE))) return 0;
    return (*e & ADDRESS) | (virt & (PAGE - 1));
}
