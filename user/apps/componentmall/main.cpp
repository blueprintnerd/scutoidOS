// Component Mall: everything ui.h can put in a window, all in one place.
// See something you like? Copy its few lines into your own program.
#include "ui.h"

static Theme look;              // the mall's normal look, for going back to after a restyle

// Two headings side by side, for the two columns.
static void headings(const char *left, const char *right) {
    ui_space(12);
    ui_row(2);
    ui_heading(left);
    ui_heading(right);
}

// Text that lines up with a button or text box next to it.
static void side_text(const char *text) {
    Box b = ui_box(theme.row_height);
    ui_text(b.x, b.y + (b.h - 16) / 2, text, theme.text);
}

// ---- a button drawn from scratch, that still works with Tab and Enter ----

static bool pinned;

// The brand kit's button that stays pressed: `selected` while it's on.
static void draw_toggle(Box b, const char *text, int state) {
    gfx_rect(b.x, b.y, b.w, b.h, theme.radius, state & (UI_HOVER | UI_FOCUS) || pinned ? theme.border : theme.button);
    int edge = state & UI_FOCUS ? 2 : 1;
    gfx_rect(b.x + edge, b.y + edge, b.w - 2 * edge, b.h - 2 * edge, theme.radius - edge, pinned ? theme.selected : theme.button);
    if (pinned) gfx_symbol(b.x + 12, b.y + (b.h - 16) / 2, SYMBOL_CHECK, 16, theme.text);
    ui_text_centered(b, text, theme.text);
}

static bool toggle_button(const char *text) {
    theme.draw_button = draw_toggle;
    bool clicked = ui_button(text);
    theme = look;
    if (clicked) pinned = !pinned;
    return clicked;
}

// ---- things that aren't in ui.h, drawn in a ui_box ----

static void progress_bar(int percent) {
    Box b = ui_box(24);
    int w = b.w - 48;
    gfx_rect(b.x, b.y + 8, w, 8, theme.radius / 2, theme.button);
    gfx_rect(b.x, b.y + 8, w * percent / 100, 8, theme.radius / 2, theme.accent);
    char text[8];
    ksnprintf(text, sizeof text, "%d%%", percent);
    ui_text(b.x + w + 12, b.y + 4, text, theme.text);
}

// Rows of comparable things. The one you clicked is `selected`.
static void table(int *chosen) {
    static constexpr const char *names[] = {"Contracts", "Release plan", "Budget"}, *kinds[] = {"Folder", "Document", "Spreadsheet"};
    for (int i = 0; i < 3; i++) {
        Box b = ui_box(28);
        if (ui_clicked(b)) *chosen = i;
        if (*chosen == i || ui_hover(b)) gfx_rect(b.x, b.y, b.w, b.h, 2, *chosen == i ? theme.selected : theme.ground);
        gfx_rect(b.x, b.y + b.h + 3, b.w, 1, 0, theme.line);
        gfx_symbol(b.x + 12, b.y + 6, i ? SYMBOL_FILE : SYMBOL_FOLDER, 16, theme.focus);
        ui_text(b.x + 38, b.y + 6, names[i], theme.text);
        ui_text(b.x + b.w / 2, b.y + 6, kinds[i], theme.faint);
    }
}

int main(int, char **) {
    Window w = {.title = "Component Mall", .width = 860};
    const char *last = "nothing yet";
    int clicks = 0, amount = 40, row = 1;
    bool apples = true, pears = false, wifi = true, dark = false;
    char name[32] = "", entered[32] = "";

    while (ui_frame(&w)) {
        look = theme;
        const char *clicked = nullptr;

        ui_heading("Buttons");
        ui_row(4);
        if (ui_primary_button("Save changes")) clicked = "Save changes";
        if (ui_button("Open folder")) clicked = "Open folder";
        if (ui_danger_button("Delete account")) clicked = "Delete account";
        if (toggle_button("Drawn from scratch")) clicked = "Drawn from scratch";
        if (clicked) { last = clicked; clicks++; }
        ui_label("Last clicked: %s (%d so far)", last, clicks);

        headings("Checkboxes and switches", "Slider and progress bar");
        ui_row(4);
        ui_checkbox("Apples", &apples);
        ui_switch("Wi-Fi", &wifi);
        ui_slider(&amount, 0, 100);
        progress_bar(amount);
        ui_row(4);
        ui_checkbox("Pears", &pears);
        ui_switch("Dark theme", &dark);
        ui_row(1);

        headings("Text box", "Fonts");
        ui_row(2);
        ui_label("Your name, then Enter");
        gfx_font(FONT_DISPLAY);
        ui_label("Hepta Slab, for headings");
        gfx_font(FONT_SANS);
        ui_row(2);
        if (ui_input(name, sizeof name)) ksnprintf(entered, sizeof entered, "%s", name);
        side_text("Golos Text, for reading and buttons");
        ui_row(2);
        ui_label(entered[0] ? "Hello, %s." : "%s", entered);
        gfx_font(FONT_MONO);
        ui_label("JetBrains Mono, for commands and code");
        gfx_font(FONT_SANS);

        ui_space(12);
        ui_heading("Rows");
        table(&row);

        headings("Pictures", "Symbols");
        ui_row(8);
        ui_image("scutoid.png", 48);
        ui_image("scutoid.png", 32);
        ui_image("scutoid.png", 24);
        ui_image("scutoid.png", 16);
        Box b = ui_box(48);
        for (int i = 0; i < 15; i++)
            gfx_symbol(b.x + i % 8 * 32, b.y + i / 8 * 28, static_cast<Symbol>(SYMBOL_ALERT + i), 20, theme.text);
        ui_row(1);

        // From the next time round, everything is drawn like this.
        theme = dark ? dark_theme() : Theme();
    }
    return 0;
}
