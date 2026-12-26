// A window that starts other programs: directory.py in C++.
// Everything it uses is in user/lib/ui.h and user/lib/scone.h.
#include "ui.h"

struct App {
    const char *name;           // what you'd type at the prompt
    const char *label;
    uint32_t color;
    bool text;
};

// Add your own programs here.

static const App apps[] = {
    {"paint", "Paint", 0xE05561, false},
    {"example", "Quiz", 0x8CC265, true},
    {"ps", "Processes", 0xE5C07B, true},
    {"componentmall", "CMall", 0x0000FF, false}
};

static bool app_button(const App &app) {
    Box b = ui_box(64);
    gfx_rect(b.x, b.y, b.w, b.h, theme.radius, ui_hover(b) ? 0x3A4454 : 0x2A3240);
    gfx_ellipse(b.x + 12, b.y + 12, 40, 40, app.color, true);
    char letter[2] = {app.label[0], '\0'};
    ui_text_centered({b.x + 12, b.y + 12, 40, 40}, letter, 0x11131A, 2);
    ui_text(b.x + 64, b.y + 24, app.label, 0xFFFFFF);
    return ui_clicked(b);
}
//REMINDER: Implementing the dock
static bool app_dock() {
    int window_width = gfx_width();
    int window_height = gfx_height();
    gfx_rect(0, 0, window_width, 32, 0, 0xD7FFEE);

}

int main(int, char **) {
    theme.window = 0x0B3B36;
    theme.text = 0xD7DAE0;
    theme.title = 0xC162DE;

    Window w = {.title = "Launcher", .width = 380};
    char command[64] = "";

    while (ui_frame(&w)) {
        uint64_t s = uptime_ms() / 1000;
        ui_label("Up for %lu:%02lu", s / 60, s % 60);
        ui_animate(1000);

        int n = 0;
        for (const App &app : apps) {
            if (n++ % 2 == 0) ui_row(2); 
            if (app_button(app)) run(app.name, app.text);
        }

        ui_space(4);
        if (ui_input(command, sizeof command, "or type a command and press Enter")) {
            run(command, true);
            command[0] = '\0';
        }
        if (ui_button("Close")) ui_close();
    }
    return 0;
}
