// A window that starts other programs: directory.py in C++.
// Everything it uses is in user/lib/ui.h and user/lib/scone.h.
#include "ui.h"
#include "scone.h"


//TODO: Make the apps show in the dock

struct App {
    const char *name;
    const char *label;
    uint32_t color;
    bool text;
};


static const App apps[] = {
    {"paint", "Draw", 0xE05561, false},
    {"example", "Demo", 0x8CC265, true},
    {"ps", "Task View", 0xE5C07B, true},
    {"componentmall", "Components", 0x0000FF, false},
    {"help", "Commands", 0x0000ff, true},
    {"calculator", "UltraCalc", 0xD9D9D9, true}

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
static void app_dock() {
    //ClipE2E
    gfx_clip(0, 0, gfx_width(), gfx_height());
    int dock_loc_h = gfx_height() - 32;
    gfx_rect(0, dock_loc_h, gfx_width(), 32, 0, 0xD9D9D9);
    //NOTES: from now on treat the dockloch as the window height so nothing overwrites it

    int64_t now = unix_time();
    if (now) {
        char clock[8];
        int minutes = static_cast<int>(now / 60 % (24 * 60));
        ksnprintf(clock, sizeof clock, "%02d:%02d", minutes / 60, minutes % 60);
        ui_text_centered({gfx_width() - 80, dock_loc_h, 80, 32}, clock, 0x11131A);
    }

}

int main(int, char **) {
    theme.window = 0x1E2430;
    theme.text = 0xD7DAE0;
    theme.title = 0x0B3B36;

    int nheight = gfx_height() - 32;

    Window w = {.title = "Launcher", .width = gfx_width(), .height = nheight};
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
        if (ui_input(command, sizeof command, "Type a command here")) {
            run(command, true);
            command[0] = '\0';
        }
        if (ui_button("Close")) ui_close();
        app_dock();

    }
    return 0;
}
