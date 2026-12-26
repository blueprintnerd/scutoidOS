#include "ui.h"

// How it works: after each event, the program's loop runs twice. The first time,
// widgets react to the event (ui_button returns true). The second time there's no
// event, so everything is drawn as it ended up, and that's what gets shown.

Theme theme;

namespace {

struct {
    Window *window;             // null when nothing is open
    bool closing, reacting;
    bool open;                  // on the screen, rather than only being measured
    bool auto_height;
    int wait_ms;

    // the event being reacted to
    int mouse_x, mouse_y, buttons, key;
    bool pressed, released;

    // widgets are known by their number in the frame
    int next_id, last_count, focus, active;
    int caret, caret_id;

    // layout
    int y, bottom;
    int row_count, row_at, row_height;
    bool placed;
    Box place;
} ui;

Box body() {
    Window *w = ui.window;
    if (w->fullscreen || w->desktop) return {0, 0, screen_width(), screen_height()};
    return {0, 0, w->width, w->height};
}

bool inside(Box b, int x, int y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }

// A filled box with an outline: the outline's colour, with the inside drawn over it.
void outlined(Box b, int radius, uint32_t fill, uint32_t line, int thick = 1) {
    gfx_rect(b.x, b.y, b.w, b.h, radius, line);
    gfx_rect(b.x + thick, b.y + thick, b.w - 2 * thick, b.h - 2 * thick, radius - thick, fill);
}

void clear_input() {
    ui.key = 0;
    ui.pressed = ui.released = false;
}

void begin() {
    ui.last_count = ui.next_id;
    ui.next_id = 0;
    ui.wait_ms = 3600 * 1000;
    ui.row_count = 0;
    ui.placed = false;

    Box b = body();
    gfx_clip(0, 0, b.w, b.h);
    gfx_rect(0, 0, b.w, b.h, 0, theme.window);
    ui.y = ui.bottom = theme.padding;
}

void react_to(const Event &e) {
    Window *w = ui.window;
    if (e.type == Event::KEY) {
        ui.key = e.key;
        if (e.key == 3 || (e.key == 27 && w->esc_closes)) ui.closing = true;
        if (e.key == '\t' && ui.next_id) ui.focus = (ui.focus + 1) % ui.next_id;
    }
    if (e.type == Event::CLOSE) ui.closing = true;
    if (e.type != Event::MOUSE) return;
    ui.pressed = (e.buttons & 1) && !(ui.buttons & 1);
    ui.released = !(e.buttons & 1) && (ui.buttons & 1);
    ui.mouse_x = e.x;
    ui.mouse_y = e.y;
    ui.buttons = e.buttons;
}

// The box for the next widget.
Box take(int height) {
    if (ui.placed) { ui.placed = false; return ui.place; }
    Box b = body();
    int x = b.x + theme.padding, w = b.w - 2 * theme.padding;
    Box r = {x, ui.y, w, height};
    if (ui.row_count) {
        int space = w - (ui.row_count - 1) * theme.spacing;
        // Work out both edges from the total, so rounding never leaves a gap at the end.
        int left = space * ui.row_at / ui.row_count, right = space * (ui.row_at + 1) / ui.row_count;
        r.x = x + left + ui.row_at * theme.spacing;
        r.w = right - left;
        if (height > ui.row_height) ui.row_height = height;
        if (++ui.row_at < ui.row_count) {
            if (r.y + height > ui.bottom) ui.bottom = r.y + height;
            return r;
        }
        height = ui.row_height;
        ui.row_count = 0;
    }
    ui.y += height;
    if (ui.y > ui.bottom) ui.bottom = ui.y;
    ui.y += theme.spacing;
    return r;
}

// Gives a widget its number, and works out what the mouse and keys did to it.
struct Reaction { int id; bool clicked; int state; };
Reaction control(Box b) {
    int id = ui.next_id++;
    bool over = inside(b, ui.mouse_x, ui.mouse_y) && inside(body(), ui.mouse_x, ui.mouse_y);
    if (ui.pressed && over) ui.focus = ui.active = id;
    bool clicked = ui.released && over && ui.active == id;
    int state = (over ? int{UI_HOVER} : 0) | (ui.focus == id ? int{UI_FOCUS} : 0);
    if (ui.active == id && (ui.buttons & 1)) state |= over ? int{UI_DOWN} : 0;
    else if (ui.active == id) ui.active = -1;
    return {id, clicked, state};
}

bool key_click(const Reaction &r) { return (r.state & UI_FOCUS) && (ui.key == '\n' || ui.key == ' '); }

}

// Makes the real window match what's in the Window and the theme.
static bool show_window(Window *w) {
    WindowStyle s;
    s.x = w->x;
    s.y = w->y;
    s.fullscreen = w->fullscreen;
    s.desktop = w->desktop;
    s.dock = w->dock;
    s.title = theme.title;
    s.title_text = theme.title_text;
    s.shadow = theme.shadow;
    s.title_height = theme.title_height;
    s.radius = theme.window_radius;
    return ui.open ? gfx_change(w->title, w->width, w->height, s) : gfx_open(w->title, w->width, w->height, s);
}

bool ui_frame(Window *w) {
    if (!ui.window) {
        if (!screen_width()) return false;
        ui = {};
        ui.window = w;
        ui.active = ui.caret_id = -1;
        ui.mouse_x = ui.mouse_y = -1;
        ui.auto_height = w->height == 0;
        // The first time round draws nothing. It only finds out how tall everything is.
        gfx_target(nullptr, 0, 0);
        begin();
        return true;
    }
    bool whole = w->fullscreen || w->desktop;
    int height = w->height;
    if (ui.auto_height && !whole) w->height = ui.bottom + theme.padding;
    if (ui.closing || !show_window(w)) {
        if (ui.auto_height) w->height = 0;
        ui.window = nullptr;
        if (ui.open) gfx_end();
        return false;
    }
    if (!ui.open) { ui.open = true; mouse_position(&ui.mouse_x, &ui.mouse_y); ui.reacting = true; }
    if (ui.reacting || w->height != height) {
        ui.reacting = false;
        clear_input();
        begin();
        return true;
    }
    gfx_flush();
    Event e = next_event(static_cast<uint64_t>(ui.wait_ms));
    clear_input();
    react_to(e);
    ui.reacting = e.type != Event::NONE;
    begin();
    return true;
}

void ui_close() { ui.closing = true; }
void ui_animate(int ms) { if (ms >= 0 && ms < ui.wait_ms) ui.wait_ms = ms; }

void ui_label(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    int lines = 1;
    for (const char *c = buf; *c; c++) lines += *c == '\n';
    Box b = take(lines * 16 * theme.text_scale + 4);
    ui_text(b.x, b.y + 2, buf, theme.text, theme.text_scale);
}

bool ui_button(const char *text) {
    Box b = take(theme.row_height);
    Reaction r = control(b);
    if (theme.draw_button) theme.draw_button(b, text, r.state);
    else {
        bool focus = r.state & UI_FOCUS;
        uint32_t fill = r.state & UI_DOWN ? theme.button_down : r.state & UI_HOVER ? theme.button_hover : theme.button;
        outlined(b, theme.radius, fill, focus ? theme.accent : theme.border, focus ? 2 : 1);
        ui_text_centered(b, text, theme.button_text, theme.text_scale);
    }
    return r.clicked || key_click(r);
}

bool ui_checkbox(const char *text, bool *on) {
    Box b = take(16 * theme.text_scale + 6);
    Reaction r = control(b);
    bool changed = r.clicked || key_click(r);
    if (changed) *on = !*on;
    int size = b.h - 6;
    Box square = {b.x, b.y + 3, size, size};
    outlined(square, theme.radius / 2, r.state & UI_HOVER ? theme.button_hover : theme.button,
             r.state & UI_FOCUS ? theme.accent : theme.border);
    if (*on) gfx_rect(square.x + 4, square.y + 4, size - 8, size - 8, theme.radius / 4, theme.accent);
    ui_text(b.x + size + 8, b.y + 3, text, theme.text, theme.text_scale);
    return changed;
}

bool ui_slider(int *value, int min, int max) {
    Box b = take(22);
    Reaction r = control(b);
    constexpr int KNOB = 12;
    int old = *value, range = max > min ? max - min : 1, travel = b.w > KNOB ? b.w - KNOB : 1;
    if (ui.active == r.id && (ui.buttons & 1)) *value = min + ((ui.mouse_x - b.x - KNOB / 2) * range + travel / 2) / travel;
    if (r.state & UI_FOCUS) *value += (ui.key == KEY_RIGHT) - (ui.key == KEY_LEFT);
    if (*value > max) *value = max;
    if (*value < min) *value = min;
    int at = b.x + (*value - min) * travel / range;
    gfx_rect(b.x, b.y + b.h / 2 - 2, b.w, 4, theme.radius / 3, theme.border);
    gfx_rect(b.x, b.y + b.h / 2 - 2, at - b.x, 4, theme.radius / 3, theme.accent);
    outlined({at, b.y + 2, KNOB, b.h - 4}, theme.radius / 2, r.state & UI_HOVER ? theme.button_hover : theme.button,
             r.state & UI_FOCUS ? theme.accent : theme.border);
    return *value != old;
}

bool ui_input(char *text, size_t size, const char *hint) {
    Box b = take(theme.row_height);
    Reaction r = control(b);
    int len = static_cast<int>(strlen(text)), space = b.w - 14;
    auto width_of = [&](int from, int to) { return gfx_text_width(text + from, static_cast<size_t>(to - from), theme.text_scale); };
    // The first letter to show, so that the caret is always in view.
    auto first_shown = [&] {
        int i = 0;
        while (i < ui.caret && width_of(i, ui.caret) > space) i++;
        return i;
    };
    bool focus = r.state & UI_FOCUS;
    if (focus && ui.caret_id != r.id) { ui.caret_id = r.id; ui.caret = len; }
    if (ui.caret_id == r.id && ui.caret > len) ui.caret = len;      // the program changed the text
    int first = focus ? first_shown() : 0;
    if (focus && ui.pressed) {
        // Go to whichever gap between letters is nearest the mouse.
        int target = ui.mouse_x - b.x - 6, at = first;
        while (at < len && (width_of(first, at) + width_of(first, at + 1)) / 2 < target) at++;
        ui.caret = at;
    }
    bool entered = false;
    if (focus) {
        int &at = ui.caret;
        switch (ui.key) {
        case '\n': entered = true; break;
        case KEY_LEFT: if (at) at--; break;
        case KEY_RIGHT: if (at < len) at++; break;
        case KEY_HOME: at = 0; break;
        case KEY_END: at = len; break;
        case '\b':
            if (at) { memmove(text + at - 1, text + at, static_cast<size_t>(len - at + 1)); at--; }
            break;
        case KEY_DELETE:
            if (at < len) memmove(text + at, text + at + 1, static_cast<size_t>(len - at));
            break;
        default:
            if (ui.key < 32 || ui.key > 126 || static_cast<size_t>(len) + 1 >= size) break;
            memmove(text + at + 1, text + at, static_cast<size_t>(len - at + 1));
            text[at++] = static_cast<char>(ui.key);
        }
        len = static_cast<int>(strlen(text));
        first = first_shown();
    }
    outlined(b, theme.radius, theme.button, focus ? theme.accent : theme.border);
    int y = b.y + (b.h - 16 * theme.text_scale) / 2;
    const char *shown = len ? text + first : hint;
    size_t n = strlen(shown);
    while (n && gfx_text_width(shown, n, theme.text_scale) > space + 4) n--;
    gfx_text(b.x + 6, y, shown, n, len ? theme.button_text : theme.faint, theme.text_scale);
    if (focus) gfx_rect(b.x + 6 + width_of(first, ui.caret), y, 2, 16 * theme.text_scale, 0, theme.accent);
    return entered;
}

void ui_row(int count) {
    ui.row_count = count > 0 ? count : 0;
    ui.row_at = 0;
    ui.row_height = 0;
}
void ui_space(int pixels) { ui.y += pixels; }
void ui_place(int x, int y, int w, int h) {
    Box b = body();
    ui.placed = true;
    ui.place = {b.x + x, b.y + y, w, h};
    if (ui.place.y + h > ui.bottom) ui.bottom = ui.place.y + h;
}
Box ui_box(int height) { return take(height); }

bool ui_hover(Box b) { return inside(b, ui.mouse_x, ui.mouse_y); }
bool ui_clicked(Box b) { return ui.pressed && ui_hover(b); }
bool ui_held(Box b) { return (ui.buttons & 1) && ui_hover(b); }
int ui_key() { return ui.key; }

void ui_text(int x, int y, const char *s, uint32_t color, int scale) { gfx_text(x, y, s, strlen(s), color, scale); }
void ui_text_centered(Box b, const char *s, uint32_t color, int scale) {
    int w = gfx_text_width(s, strlen(s), scale);
    ui_text(b.x + (b.w - w) / 2, b.y + (b.h - 16 * scale) / 2, s, color, scale);
}
