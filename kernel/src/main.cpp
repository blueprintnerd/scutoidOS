#include <cstdint>
#include <cstddef>
#include "limine.h"
#include "cpu.h"
#include "klib.h"
#include "panic.h"
#include "pmm.h"
#include "task.h"
#include "vmm.h"

// Set the base revision to 3, the latest base revision described by the Limine
// boot protocol specification.
namespace {

__attribute__((used, section(".limine_requests")))
volatile std::uint64_t limine_base_revision[] = LIMINE_BASE_REVISION(3);

__attribute__((used, section(".limine_requests")))
volatile limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0,
    .response = nullptr,
};

__attribute__((used, section(".limine_requests")))
volatile limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0,
    .response = nullptr,
};

__attribute__((used, section(".limine_requests")))
volatile limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0,
    .response = nullptr,
};

// The programs listed in limine.conf.
__attribute__((used, section(".limine_requests")))
volatile limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0,
    .response = nullptr,
    .internal_module_count = 0,
    .internal_modules = nullptr,
};

__attribute__((used, section(".limine_requests")))
volatile limine_date_at_boot_request date_request = {
    .id = LIMINE_DATE_AT_BOOT_REQUEST_ID,
    .revision = 0,
    .response = nullptr,
};

__attribute__((used, section(".limine_requests_start")))
volatile std::uint64_t limine_requests_start_marker[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests_end")))
volatile std::uint64_t limine_requests_end_marker[] = LIMINE_REQUESTS_END_MARKER;

}

namespace {

// I have no idea why the limine github insists on nonsense variable names
void halt() {
    for (;;) {
        asm ("hlt");
    }
}

// Let programs use floating point. The kernel itself never does.
void enable_floating_point() {
    std::uint64_t cr0, cr4;
    asm volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 = (cr0 & ~(1ull << 2 | 1ull << 3)) | 1ull << 1;     // no emulation, no lazy switching
    asm volatile ("mov %0, %%cr0" : : "r"(cr0));
    asm volatile ("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= 1ull << 9 | 1ull << 10;                          // OSFXSR, OSXMMEXCPT
    asm volatile ("mov %0, %%cr4" : : "r"(cr4));
}

}

// The whole job of the kernel is memory, processes and passing messages between
// them. Drivers, the terminal, the shell and Python are ordinary programs in user/.
extern "C" void kmain() {
    if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision)) {
        halt();
    }

    limine_framebuffer *fb = nullptr;
    if (framebuffer_request.response && framebuffer_request.response->framebuffer_count) {
        fb = framebuffer_request.response->framebuffers[0];
    }
    panic_init(fb);
    if (!memmap_request.response || !hhdm_request.response) panic("the bootloader gave us no memory map");

    pmm_init(memmap_request.response, hhdm_request.response->offset);
    cpu_init();
    vmm_init();
    enable_floating_point();
    modules_init(module_request.response);
    if (fb && fb->bpp == 32) {
        system_info.fb_address = reinterpret_cast<std::uint64_t>(fb->address) - hhdm;
        system_info.fb_width = static_cast<std::uint32_t>(fb->width);
        system_info.fb_height = static_cast<std::uint32_t>(fb->height);
        system_info.fb_pitch = static_cast<std::uint32_t>(fb->pitch);
        system_info.fb_red_shift = fb->red_mask_shift;
        system_info.fb_green_shift = fb->green_mask_shift;
        system_info.fb_blue_shift = fb->blue_mask_shift;
    }

    if (date_request.response) system_info.boot_time = date_request.response->timestamp;

    // init starts everything else.
    std::int64_t pid = task_spawn("init", "init", 5, KERNEL_PID);
    if (pid != INIT_PID) panic("couldn't start init (error %ld): is it in limine.conf?", pid);
    wake(find_task(pid), 0);
    schedule();
}
