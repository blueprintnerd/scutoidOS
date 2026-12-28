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
    int workspace = gfx_height() - 58;

    Window w = {.title = "About scutoidOS", .width = gfx_width() / 2, .height = workspace / 2};

    while (ui_frame(&w)) {
        gfx_symbol(24, 24, SYMBOL_SCUTOIDOS, 40, theme.heading);
        ui_place(24, 88, w.width * 60 / 100 - 48, w.height - 112);
        Box b = ui_box(0);
        b.y += text_wrapped(b, "scutoidOS 1.0 (Scone)", theme.text);
        text_wrapped(b, "Operating system by Scutoid.", theme.faint);
    }
}

int main(int, char **) {
    about();
    return 0;
}
