#pragma once
#include <stdint.h>
#include "pmm.h"

// Virtual memory manager: address spaces. The upper half (the kernel) is the
// same in all of them; the lower half belongs to one process.

typedef uint64_t AddressSpace;      // physical address of the top page table

enum MapFlags : uint64_t {
    MAP_WRITE = 1ull << 1,
    MAP_EXECUTE = 1ull << 8,        // turned into the absence of the no-execute bit
    MAP_COMBINE = 1ull << 9,        // write-combining, for the framebuffer
    MAP_UNCACHED = 1ull << 11,      // for hardware registers
    MAP_BORROWED = 1ull << 10,      // the page isn't ours: don't free it with the address space
};

void vmm_init();
AddressSpace vmm_create();                      // 0 if out of memory
void vmm_destroy(AddressSpace as);              // also frees the pages in it
void vmm_switch(AddressSpace as);               // 0: just the kernel
bool vmm_map(AddressSpace as, uint64_t virt, uint64_t phys, uint64_t flags);
void vmm_unmap(AddressSpace as, uint64_t virt);
// The physical address behind a user address, or 0 if it isn't mapped (or,
// with `write`, isn't writable).
uint64_t vmm_lookup(AddressSpace as, uint64_t virt, bool write);
