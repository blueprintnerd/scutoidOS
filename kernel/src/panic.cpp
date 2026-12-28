#include "panic.h"
#include "font.h"
#include "klib.h"
#include "serial.h"

static limine_framebuffer *screen;

void panic_init(limine_framebuffer *fb) { screen = fb; }

void panic(const char *fmt, ...) {
    __asm__ volatile ("cli");
    char text[512] = "\n*** KERNEL PANIC ***\n";
    size_t n = strlen(text);
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(text + n, sizeof text - n, fmt, ap);
    va_end(ap);

    if (serial_present()) { serial_init(); serial_write(text); serial_write("\nSystem halted.\n"); }
    if (screen && screen->bpp == 32) {
        // White on red across the top of the screen.
        auto *pixels = static_cast<volatile uint32_t *>(screen->address);
        size_t stride = screen->pitch / 4, x = 1, y = 0;
        // The brand kit's danger colour.
        uint32_t red = 0xB3u << screen->red_mask_shift | 0x26u << screen->green_mask_shift | 0x1Eu << screen->blue_mask_shift;
        for (size_t i = 0; i < stride * 128 && i / stride < screen->height; i++) pixels[i] = red;
        for (const char *c = text; *c; c++) {
            if (*c == '\n' || (x + 1) * 8 > screen->width) { x = 1; y++; }
            if (*c < 32 || *c > 126 || (y + 1) * 16 > screen->height) continue;
            for (size_t j = 0; j < 16; j++)
                for (size_t k = 0; k < 8; k++)
                    if (font_8x16[*c - 32][j] & (0x80 >> k)) pixels[(y * 16 + j) * stride + x * 8 + k] = 0xFFFFFFFF;
            x++;
        }
    }
    halt_forever();
}
