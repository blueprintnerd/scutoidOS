// A starter program: copy this file, rename it, rebuild, and type its name.
// Everything you can call is listed in user/lib/scone.h.
#include "scone.h"

int main(int argc, char **argv) {
    char name[64];
    if (argc > 1) {
        ksnprintf(name, sizeof name, "%s", argv[1]);        // "hello Bob"
    } else if (readline("What's your name? ", name, sizeof name) < 0) {
        return 1;                                           // Ctrl+C or Ctrl+D
    }
    kprintf("Hello, %s!\n", name);

    print("Press g for graphics, or any other key to finish.\n");
    if (read_key() != 'g') return 0;

    if (!gfx_begin()) return 1;
    gfx_cursor(true);
    int x = gfx_width() / 2, y = gfx_height() / 2;
    for (;;) {
        gfx_rect(0, 0, gfx_width(), gfx_height(), 0, 0x1B2B3A);
        gfx_ellipse(x - 40, y - 40, 80, 80, 0xE5C07B, true);
        gfx_text(20, 20, "Click to move the ball. Press any key to finish.", 48, 0xFFFFFF, 1);
        gfx_flush();

        Event e = next_event(1000);                         // wait up to a second
        if (e.type == Event::KEY) break;
        if (e.type == Event::MOUSE && e.buttons & 1) { x = e.x; y = e.y; }
    }
    gfx_end();
    return 0;
}
