// Component Mall: everything ui.h can put in a window, all in one place.
// See something you like? Copy its few lines into your own program.
#include "ui.h"

static Theme look;              // the mall's normal look, for going back to after a restyle

static void heading(const char *text) {
    ui_space(4);
    gfx_font(FONT_BOLD);
    theme.text = theme.accent;
    ui_label("%s", text);
    theme = look;
    gfx_font(FONT_SANS);
}

// Text that lines up with a button or text box next to it.
static void side_text(const char *text) {
    Box b = ui_box(theme.row_height);
    ui_text(b.x, b.y + (b.h - 16) / 2, text, theme.text);
}

// ---- restyled buttons: change `theme`, make the button, change it back ----

static bool color_button(const char *text, uint32_t normal, uint32_t hover, uint32_t down) {
    theme.button = theme.border = normal;
    theme.button_hover = hover;
    theme.button_down = down;
    theme.button_text = 0xFFFFFF;
    bool clicked = ui_button(text);
    theme = look;
    return clicked;
}

static bool round_button(const char *text, int radius) {
    theme.radius = radius;
    bool clicked = ui_button(text);
    theme = look;
    return clicked;
}

static bool big_button(const char *text) {
    theme.text_scale = 2;
    theme.row_height = 48;
    bool clicked = ui_button(text);
    theme = look;
    return clicked;
}

// ---- a button drawn from scratch, that still works with Tab and Enter ----

static void draw_raised(Box b, const char *text, int state) {
    int sink = state & UI_DOWN ? 4 : 0;
    gfx_rect(b.x, b.y + 4, b.w, b.h - 4, theme.radius, 0x5E8C41);
    gfx_rect(b.x, b.y + sink, b.w, b.h - 4, theme.radius, state & UI_HOVER ? 0x9BD675 : 0x8CC265);
    ui_text_centered({b.x, b.y + sink, b.w, b.h - 4}, text, 0x11131A);
    if (state & UI_FOCUS) gfx_rect(b.x + b.w / 2 - 12, b.y + sink + b.h - 12, 24, 2, 0, 0x11131A);
}

static bool raised_button(const char *text) {
    theme.draw_button = draw_raised;
    theme.row_height = 48;
    bool clicked = ui_button(text);
    theme = look;
    return clicked;
}

// ---- things that aren't in ui.h, drawn in a ui_box ----

static bool toggle(const char *text, bool *on) {
    Box b = ui_box(24);
    bool clicked = ui_clicked(b);
    if (clicked) *on = !*on;
    gfx_rect(b.x, b.y, 44, 24, 12, *on ? theme.accent : theme.border);
    gfx_ellipse(b.x + (*on ? 23 : 3), b.y + 3, 18, 18, 0xFFFFFF, true);
    ui_text(b.x + 54, b.y + 4, text, theme.text);
    return clicked;
}

static void progress_bar(int percent) {
    Box b = ui_box(24);
    gfx_rect(b.x, b.y, b.w, b.h, theme.radius, theme.border);
    gfx_rect(b.x, b.y, b.w * percent / 100, b.h, theme.radius, theme.accent);
    char text[8];
    ksnprintf(text, sizeof text, "%d%%", percent);
    ui_text_centered(b, text, 0xFFFFFF);
}

static const uint32_t colors[] = {0x3B6EA5, 0xE05561, 0x4E9A3B, 0xC162DE, 0xD18F52};

static void color_picker(uint32_t *chosen) {
    Box b = ui_box(24);
    for (uint32_t c : colors) {
        Box dot = {b.x, b.y, 24, 24};
        if (ui_clicked(dot)) *chosen = c;
        gfx_ellipse(dot.x, dot.y, 24, 24, c, true);
        if (*chosen == c) gfx_ellipse(dot.x + 8, dot.y + 8, 8, 8, 0xFFFFFF, true);
        b.x += 32;
    }
}

int main(int, char **) {
    Window w = {.title = "Component Mall", .width = 680};
    const char *last = "nothing yet";
    int clicks = 0, amount = 40, radius = theme.radius;
    bool apples = true, pears = false, wifi = true, dark = false;
    uint32_t accent = theme.accent;
    char name[32] = "", entered[32] = "";

    while (ui_frame(&w)) {
        look = theme;
        const char *clicked = nullptr;

        heading("Buttons");
        ui_row(4);
        if (ui_button("Normal")) clicked = "Normal";
        if (color_button("Colored", 0xE05561, 0xEA7780, 0xB8404B)) clicked = "Colored";
        if (round_button("Pill", 15)) clicked = "Pill";
        if (round_button("Square", 0)) clicked = "Square";
        ui_row(2);
        if (big_button("Big")) clicked = "Big";
        if (raised_button("Drawn from scratch")) clicked = "Drawn from scratch";
        if (clicked) { last = clicked; clicks++; }
        ui_label("Last clicked: %s (%d so far)", last, clicks);

        heading("Checkboxes and a switch");
        ui_row(3);
        ui_checkbox("Apples", &apples);
        ui_checkbox("Pears", &pears);
        toggle(wifi ? "On" : "Off", &wifi);

        heading("Slider and progress bar");
        ui_row(2);
        ui_slider(&amount, 0, 100);
        progress_bar(amount);

        heading("Text box");
        ui_row(2);
        if (ui_input(name, sizeof name, "type your name, then Enter")) ksnprintf(entered, sizeof entered, "%s", name);
        char hello[48] = "";
        if (entered[0]) ksnprintf(hello, sizeof hello, "Hello, %s!", entered);
        side_text(hello);

        // TODO: Replace these meh fonts
        heading("Labels");
        ui_row(3);
        ui_label("Roboto");
        gfx_font(FONT_BOLD);
        ui_label("Roboto Medium");
        gfx_font(FONT_MONO);
        ui_label("Roboto Mono");
        gfx_font(FONT_SANS);

        heading("Change the theme");
        ui_row(3);
        ui_checkbox("Dark", &dark);
        ui_slider(&radius, 0, 15);
        color_picker(&accent);
        ui_label("The slider is how round the corners are: %d", radius);

        ui_space(4);
        if (ui_button("Close")) ui_close();

        // From the next time round, everything is drawn like this.
        theme = Theme();
        if (dark) {
            theme.window = 0x1E2430;
            theme.text = theme.button_text = 0xD7DAE0;
            theme.button = 0x2A3240;
            theme.button_hover = 0x3A4454;
            theme.button_down = 0x4A566A;
            theme.border = 0x56617A;
        }
        theme.accent = theme.title = accent;
        theme.radius = radius;
        theme.window_radius = radius ? radius + 2 : 0;
    }
    return 0;
}
