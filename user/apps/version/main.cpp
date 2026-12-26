#include "ui.h"
#include "scone.h"

// Draws text in a box, moving to a new line when it runs out of width.
// Returns how tall it came out.
static int text_wrapped(Box b, const char *s, uint32_t color) {
    int y = b.y;
    while (*s) {
        size_t end = 0;
        for (size_t i = 1; ; i++) {
            if (s[i] != ' ' && s[i]) continue;
            if (end && gfx_text_width(s, i) > b.w) break;
            end = i;
            if (!s[i]) break;
        }
        gfx_text(b.x, y, s, end, color, 1);
        s += end;
        while (*s == ' ') s++;
        y += 20;
    }
    return y - b.y;
}

static void about() {
    theme.window = 0x1E2430;
    theme.text = 0xD7DAE0;
    theme.title = 0x0B3B36;

    int workspace = gfx_height() - 32;

    Window w = {.title = "About ScutoidOS", .width = gfx_width() / 2, .height = workspace / 2};

    while (ui_frame(&w)) {
        ui_place(16, 16, w.width * 60 / 100 - 32, w.height - 32);
        Box b = ui_box(0);
        text_wrapped(b, "ScutoidOS 1.0 (Scone)", theme.text);
    }
}

int main(int, char **) {
    about();
    return 0;
}
