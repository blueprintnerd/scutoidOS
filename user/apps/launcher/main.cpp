// A window that starts other programs: directory.py in C++.
// Everything it uses is in user/lib/ui.h and user/lib/scone.h.
#include "ui.h"
#include "scone.h"


struct App {
    const char *name;
    const char *label;
    uint32_t color;
};

// Commands that get a button too. The apps come from the app.json in each one's folder.
static const App commands[] = {
    {"ps", "Task View", 0xE5C07B},
    {"help", "Commands", 0x0000ff},
    {"terminal", "Terminal", 0x56B6C2}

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
// A button for each open window. Clicking the one in use minimizes it.
static void dock_apps(int y) {
    int x = 6;
    WindowInfo w = {};
    while (next_window(&w)) {
        Box b = {x, y + 4, 150, 24};
        if (b.x + b.w > gfx_width() - 80) break;        // the clock is there
        gfx_rect(b.x, b.y, b.w, b.h, theme.radius, w.focused ? 0xFFFFFF : ui_hover(b) ? 0xEDEDED : 0xC4C8CE);
        gfx_ellipse(b.x + 7, b.y + 7, 10, 10, w.color, true);
        gfx_clip(b.x, b.y, b.w - 6, b.h);               // a long title gets cut off
        ui_text(b.x + 24, b.y + 4, w.title, w.minimized ? 0x6B717D : 0x11131A);
        gfx_clip(0, 0, gfx_width(), gfx_height());
        if (ui_clicked(b)) {
            if (w.focused) minimize_window(w.id);
            else focus_window(w.id);
        }
        x += b.w + 6;
    }
}

//REMINDER: Implementing the dock
static void app_dock() {
    //ClipE2E
    gfx_clip(0, 0, gfx_width(), gfx_height());
    int dock_loc_h = gfx_height() - 32;
    gfx_rect(0, dock_loc_h, gfx_width(), 32, 0, 0xD9D9D9);
    dock_apps(dock_loc_h);
    //NOTES: from now on treat the dock-loc-h as the window height so nothing overwrites it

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

    // Behind all the other windows, except for the dock at the bottom.
    Window w = {.title = "Launcher", .desktop = true, .dock = 32, .esc_closes = false};
    char command[64] = "";

    while (ui_frame(&w)) {
        uint64_t s = uptime_ms() / 1000;
        ui_label("Up for %lu:%02lu", s / 60, s % 60);
        ui_animate(1000);

        int n = 0;
        for (const AppInfo &app : installed_apps) {
            if (!app.launcher) continue;
            if (n++ % 2 == 0) ui_row(2);
            if (app_button({app.id, app.name, app.color})) launch(app.id);
        }
        for (const App &app : commands) {
            if (n++ % 2 == 0) ui_row(2); 
            if (app_button(app)) launch(app.name);
        }
        //TODO: how to shift up a widget...
        // space:8 for full size widget

        ui_space(8);
        if (ui_input(command, sizeof command, "Type a command here")) {
            launch(command);
            command[0] = '\0';
        }
        if (ui_button("Close")) ui_close();
        app_dock();

    }
    return 0;
}
