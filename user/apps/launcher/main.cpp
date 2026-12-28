// A window that starts other programs: directory.py in C++.
// Everything it uses is in user/lib/ui.h and user/lib/scone.h.
#include "ui.h"
#include "scone.h"


struct App {
    const char *name;
    const char *label;
    uint32_t color;
    char symbol;            // from Symbol in scone.h. Without one, it's the first letter of the label
};

// From the brand kit: headers and the dock, text on them, and the page behind everything.
constexpr uint32_t PINE = 0x0B3B36, TEAL = 0x0F766E, BRONZE = 0xD3AC69, ON_PINE = 0xFFFFFF, ON_PINE_SOFT = 0xB9D6D0, ON_BRONZE = 0x15201D;
constexpr int MARGIN = 40, TITLE = 44, DOCK_STEP = 50, DOCK = DOCK_STEP + 8, COLUMNS = 4;

// Commands that get a button too. The apps come from the app.json in each one's folder.
static const App commands[] = {
    {"ps", "Task View", PINE, SYMBOL_WINDOW},
    {"help", "Commands", PINE, SYMBOL_INFO},
    {"terminal", "Terminal", PINE, SYMBOL_TERMINAL}

};

static bool app_button(const App &app) {
    Box b = ui_box(64);
    if (ui_hover(b)) gfx_rect(b.x, b.y, b.w, b.h, theme.radius, theme.ground);
    if (!gfx_icon(b.x + 12, b.y + 12, app.name, 40)) {      // the "icon" in its app.json. Without one, its color
        gfx_rect(b.x + 12, b.y + 12, 40, 40, 8, app.color);
        char letter[2] = {app.label[0], '\0'};
        gfx_font(FONT_DISPLAY, 20);
        if (app.symbol) gfx_symbol(b.x + 22, b.y + 22, static_cast<Symbol>(app.symbol), 20, ON_PINE);
        else ui_text_centered({b.x + 12, b.y + 12, 40, 40}, letter, ON_PINE);
    }
    gfx_font(FONT_BOLD);
    ui_text(b.x + 64, b.y + 24, app.label, theme.text);
    gfx_font(FONT_SANS);
    return ui_clicked(b);
}

// The terrain of this release, from the brand kit's Scutoid.terrain('1.0'). It fills the screen, and what doesn't fit is cut off.
static void wallpaper() {
    int w = gfx_width(), h = w * 5 / 8;                     // it's 1600 x 1000
    if (h < gfx_height()) { h = gfx_height(); w = h * 8 / 5; }
    gfx_image((gfx_width() - w) / 2, (gfx_height() - h) / 2, "wallpaper.png", w, h);
}

// The white part that everything is on, with its title on the slope.
static void plane(const char *title, int bottom) {
    int top = MARGIN + TITLE, r = theme.window_radius;
    gfx_font(FONT_DISPLAY, 18);
    gfx_step(MARGIN, MARGIN, 24 + gfx_text_width(title, strlen(title)) + 8, TITLE, r, theme.window);
    ui_text(MARGIN + 24, MARGIN + (TITLE - gfx_text_height()) / 2, title, theme.heading);
    gfx_font(FONT_SANS);
    gfx_rect(MARGIN, top, gfx_width() - 2 * MARGIN, bottom - top, r, theme.window);
    gfx_rect(MARGIN, top, r, r, 0, theme.window);           // not round where the title meets it
}

// A button for each open window. Clicking the one in use minimizes it. Returns where they end.
static int dock_apps(int x, int y, bool draw) {
    WindowInfo w = {};
    gfx_font(FONT_BOLD);
    while (next_window(&w)) {
        int text = gfx_text_width(w.title, strlen(w.title));
        Box b = {x, y + 6, 12 + 16 + 8 + (text < 150 ? text : 150) + 12, 38};
        if (b.x + b.w > gfx_width() - 80 - gfx_step_width(DOCK_STEP)) break;     // the clock is there
        x += b.w + 4;
        if (!draw) continue;
        uint32_t color = w.focused ? ON_BRONZE : w.minimized && !ui_hover(b) ? ON_PINE_SOFT : ON_PINE;
        if (w.focused || ui_hover(b)) gfx_rect(b.x, b.y, b.w, b.h, theme.radius, w.focused ? BRONZE : TEAL);
        gfx_symbol(b.x + 12, b.y + 11, w.terminal ? SYMBOL_TERMINAL : SYMBOL_WINDOW, 16, color);
        ui_text_cut({b.x + 36, b.y, b.w - 48, b.h}, w.title, color);
        if (ui_clicked(b)) {
            if (w.focused) minimize_window(w.id);
            else focus_window(w.id);
        }
    }
    gfx_font(FONT_SANS);
    return x;
}

//REMINDER: Implementing the dock
static void app_dock() {
    //ClipE2E
    gfx_clip(0, 0, gfx_width(), gfx_height());
    int dock_loc_h = gfx_height() - DOCK;
    // It stands on the slope, and is as wide as what's on it.
    int apps = 62, end = dock_apps(apps, dock_loc_h, false);
    gfx_step(0, dock_loc_h, end + 64, DOCK_STEP, 0, PINE);
    gfx_rect(0, dock_loc_h + DOCK_STEP, gfx_width(), DOCK - DOCK_STEP, 0, PINE);
    for (int row = 0; row < DOCK_STEP; row++)
        gfx_see_through(end + 64 + gfx_step_edge(row, DOCK_STEP) + 1, dock_loc_h + row, gfx_width(), 1);
    gfx_symbol(20, dock_loc_h + 13, SYMBOL_MARK, 24, ON_PINE);
    dock_apps(apps, dock_loc_h, true);
    //time
    int64_t now = unix_time();
    if (now) {
        char clock[8];
        int minutes = static_cast<int>(now / 60 % (24 * 60));
        ksnprintf(clock, sizeof clock, "%02d:%02d", minutes / 60, minutes % 60);
        gfx_font(FONT_BOLD);
        ui_text_centered({end, dock_loc_h, 64, DOCK_STEP}, clock, ON_PINE);
        gfx_font(FONT_SANS);
    }

}

int main(int, char **) {
    theme.padding = MARGIN + 24;        // so that things go on the plane

    // Behind all the other windows, except for the dock at the bottom.
    Window w = {.title = "Launcher", .desktop = true, .dock = DOCK, .esc_closes = false};
    char command[64] = "";
    int bottom = 0;                     // of the plane, which is as tall as what was on it last time

    while (ui_frame(&w)) {
        wallpaper();
        plane("Apps", bottom);
        ui_space(MARGIN + TITLE + 16 - theme.padding);
        ui_animate(1000);

        int n = 0;
        for (const AppInfo &app : installed_apps) {
            if (!app.launcher) continue;
            if (n++ % COLUMNS == 0) ui_row(COLUMNS);
            if (app_button({app.id, app.name, app.color, 0})) launch(app.id);
        }
        for (const App &app : commands) {
            if (n++ % COLUMNS == 0) ui_row(COLUMNS);
            if (app_button(app)) launch(app.name);
        }
        ui_row(1);      // so a row that isn't full doesn't leave room for the next thing beside the last one
        //TODO: how to shift up a widget...
        // space:8 for full size widget

        ui_space(8);
        ui_label("Run a command");
        if (ui_input(command, sizeof command)) {
            launch(command);
            command[0] = '\0';
        }
        ui_space(8);
        ui_row(COLUMNS);
        if (ui_button("Close launcher")) ui_close();
        uint64_t s = uptime_ms() / 1000;
        Box up = ui_box(theme.row_height);
        char text[32];
        ksnprintf(text, sizeof text, "Up for %lu:%02lu", s / 60, s % 60);
        ui_text(up.x + 8, up.y + 12, text, theme.faint);
        ui_row(1);
        bottom = ui_box(0).y + 16;
        app_dock();

    }
    return 0;
}
