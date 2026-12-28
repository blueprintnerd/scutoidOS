#include "pmm.h"
#include "klib.h"

uint64_t hhdm;

namespace {

uint8_t *used;              // one bit per page
uint64_t pages, installed, total, available, hint;

bool test(uint64_t p) { return used[p / 8] >> (p % 8) & 1; }
void mark(uint64_t p, bool u) {
    if (u) used[p / 8] = static_cast<uint8_t>(used[p / 8] | 1 << (p % 8));
    else used[p / 8] = static_cast<uint8_t>(used[p / 8] & ~(1 << (p % 8)));
}

}

void pmm_init(volatile limine_memmap_response *map, uint64_t hhdm_offset) {
    hhdm = hhdm_offset;
    limine_memmap_entry *biggest = nullptr;
    for (uint64_t i = 0; i < map->entry_count; i++) {
        limine_memmap_entry *e = map->entries[i];
        // The rest isn't always memory: it can be a device's.
        if (e->type == LIMINE_MEMMAP_USABLE || e->type == LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE || e->type == LIMINE_MEMMAP_EXECUTABLE_AND_MODULES
            || e->type == LIMINE_MEMMAP_ACPI_RECLAIMABLE || e->type == LIMINE_MEMMAP_ACPI_NVS) installed += e->length / PAGE;
        if (e->type != LIMINE_MEMMAP_USABLE) continue;
        if (!biggest || e->length > biggest->length) biggest = e;
        uint64_t end = (e->base + e->length) / PAGE;
        if (end > pages) pages = end;
    }
    if (!biggest) return;

    // The bitmap itself lives at the start of the biggest region.
    uint64_t bytes = (pages + 7) / 8, taken = (bytes + PAGE - 1) / PAGE;
    used = static_cast<uint8_t *>(phys_to_virt(biggest->base));
    memset(used, 0xFF, bytes);
    for (uint64_t i = 0; i < map->entry_count; i++) {
        limine_memmap_entry *e = map->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE) continue;
        uint64_t first = e->base / PAGE + (e == biggest ? taken : 0);
        for (uint64_t p = first; p < (e->base + e->length) / PAGE; p++) {
            if (p == 0) continue;       // 0 means "out of memory"
            mark(p, false);
            available++;
        }
    }
    total = available;
}

uint64_t pmm_alloc(size_t count) {
    if (!count || count > available) return 0;
    // Start from where the last search ended, then try once more from the beginning.
    for (int pass = 0; pass < 2; pass++) {
        uint64_t run = 0;
        for (uint64_t p = pass ? 0 : hint; p < pages; p++) {
            if (!run && p % 8 == 0 && used[p / 8] == 0xFF) { p += 7; continue; }
            if (test(p)) { run = 0; continue; }
            if (++run < count) continue;
            uint64_t first = p + 1 - count;
            for (uint64_t i = first; i <= p; i++) mark(i, true);
            available -= count;
            hint = p + 1;
            memset(phys_to_virt(first * PAGE), 0, count * PAGE);
            return first * PAGE;
        }
    }
    return 0;
}

void pmm_free(uint64_t phys, size_t count) {
    uint64_t first = phys / PAGE;
    for (uint64_t p = first; p < first + count; p++) mark(p, false);
    available += count;
    if (first < hint) hint = first;
}

uint64_t pmm_installed_pages() { return installed; }
uint64_t pmm_total_pages() { return total; }
uint64_t pmm_free_pages() { return available; }
