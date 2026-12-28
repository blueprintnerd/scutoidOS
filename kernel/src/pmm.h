#pragma once
#include <stddef.h>
#include <stdint.h>
#include "limine.h"

// Physical memory manager: hands out 4 KiB pages of RAM.

constexpr uint64_t PAGE = 4096;

// All of RAM is also mapped at this offset ("higher half direct map").
extern uint64_t hhdm;
static inline void *phys_to_virt(uint64_t phys) { return reinterpret_cast<void *>(phys + hhdm); }

void pmm_init(volatile limine_memmap_response *map, uint64_t hhdm_offset);
// `count` zeroed pages in a row. Returns a physical address, or 0 if out of memory.
uint64_t pmm_alloc(size_t count = 1);
void pmm_free(uint64_t phys, size_t count = 1);
uint64_t pmm_installed_pages();     // all the memory in the machine that we know of
uint64_t pmm_total_pages();         // what was left for programs after booting
uint64_t pmm_free_pages();
