#include "ui.h"
#include "fonts.h"
#include "images.h"

// How it works: after each event, the program's loop runs twice. The first time,
// widgets react to the event (ui_button returns true). The second time there's no
// event, so everything is drawn as it ended up, and that's what gets shown.

Theme theme;

Theme dark_theme() {
    Theme t;
    t.window = t.field = 0x17231F;
    t.shadow = 0x000000;
    t.text = t.heading = t.button_text = 0xEDF3F1;
    t.faint = 0xA9B8B3;
    t.button = t.button_hover = 0x273833;
    t.button_down = t.line = 0x2F413B;
    t.accent = t.focus = 0x63BFB3;
    t.accent_hover = 0x83D2C7;
    t.accent_text = 0x06211D;
    t.border = 0x7F918B;
    t.danger = 0xFF9D91;
    t.danger_text = 0x3A0A06;
    t.ground = 0x0D1513;
    t.selected = 0x463819;
    return t;
}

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
    bool by_mouse;              // the last thing that happened, so there's no need to show where the keyboard is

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

// Shows that the keyboard works on this: a ring, two pixels away from it.
void ring(Box b, int radius) {
    gfx_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, radius + 4, theme.focus);
    gfx_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, radius + 2, theme.window);
}

// The brand kit has a heavier font for what you can click. Another one that the program chose stays.
struct ControlFont {
    FontState was = gfx_font_now();
    ControlFont() { if (was.font == FONT_SANS && !was.size) gfx_font(FONT_BOLD); }
    ~ControlFont() { gfx_font(was.font, was.size); }
};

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
        ui.by_mouse = false;
        if (e.key == 3 || (e.key == 27 && w->esc_closes)) ui.closing = true;
        if (e.key == '\t' && ui.next_id) ui.focus = (ui.focus + 1) % ui.next_id;
    }
    if (e.type == Event::CLOSE) ui.closing = true;
    if (e.type != Event::MOUSE) return;
    ui.pressed = (e.buttons & 1) && !(ui.buttons & 1);
    ui.released = !(e.buttons & 1) && (ui.buttons & 1);
    if (ui.pressed) ui.by_mouse = true;
    ui.mouse_x = e.x;
    ui.mouse_y = e.y;
    ui.buttons = e.buttons;
}

// Where the next widget will go, if it's this tall.
Box next_box(int height) {
    if (ui.placed) return ui.place;
    Box b = body();
    int x = b.x + theme.padding, w = b.w - 2 * theme.padding;
    if (!ui.row_count) return {x, ui.y, w, height};
    int space = w - (ui.row_count - 1) * theme.spacing;
    // Work out both edges from the total, so rounding never leaves a gap at the end.
    int left = space * ui.row_at / ui.row_count, right = space * (ui.row_at + 1) / ui.row_count;
    return {x + left + ui.row_at * theme.spacing, ui.y, right - left, height};
}

// The box for the next widget.
Box take(int height) {
    Box r = next_box(height);
    if (ui.placed) { ui.placed = false; return r; }
    if (ui.row_count) {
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

bool show_focus(const Reaction &r) { return (r.state & UI_FOCUS) && !ui.by_mouse; }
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
    if (theme.draw_button) theme.draw_button(b, text, show_focus(r) ? r.state : r.state & ~UI_FOCUS);
    else {
        ControlFont font;
        uint32_t fill = r.state & UI_DOWN ? theme.button_down : r.state & UI_HOVER ? theme.button_hover : theme.button;
        if (show_focus(r)) ring(b, theme.radius);
        // Where a hovered button is no lighter or darker, it gets an outline.
        bool line = (r.state & UI_HOVER) && theme.button_hover == theme.button;
        outlined(b, theme.radius, fill, line ? theme.border : fill);
        ui_text_centered(b, text, theme.button_text, theme.text_scale);
    }
    return r.clicked || key_click(r);
}

static bool colored_button(const char *text, uint32_t color, uint32_t hover, uint32_t letters) {
    Theme was = theme;
    theme.button = color;
    theme.button_hover = theme.button_down = hover;
    theme.button_text = letters;
    bool clicked = ui_button(text);
    theme = was;
    return clicked;
}
bool ui_primary_button(const char *text) { return colored_button(text, theme.accent, theme.accent_hover, theme.accent_text); }
bool ui_danger_button(const char *text) { return colored_button(text, theme.danger, mix(theme.danger, 0x000000, 40), theme.danger_text); }

void ui_heading(const char *text) {
    FontState was = gfx_font_now();
    gfx_font(FONT_DISPLAY, 18);
    Box b = take(gfx_text_height(theme.text_scale) + 2);
    ui_text(b.x, b.y, text, theme.heading, theme.text_scale);
    gfx_font(was.font, was.size);
}

// What a checkbox and a switch have in common. Returns the box to draw in.
static Box choice(const char *text, bool *on, int w, int h, bool *changed, uint32_t *line) {
    w *= theme.text_scale;
    h *= theme.text_scale;
    Box b = take(h + 8);
    Reaction r = control(b);
    *changed = r.clicked || key_click(r);
    if (*changed) *on = !*on;
    Box mark = {b.x, b.y + 4, w, h};
    if (show_focus(r)) ring(mark, theme.radius / 2);
    *line = *on ? theme.accent : r.state & UI_HOVER ? theme.text : theme.border;
    ui_text(b.x + w + 10, b.y + (b.h - gfx_text_height(theme.text_scale)) / 2, text, theme.text, theme.text_scale);
    return mark;
}

bool ui_checkbox(const char *text, bool *on) {
    bool changed;
    uint32_t line;
    Box b = choice(text, on, 20, 20, &changed, &line);
    outlined(b, theme.radius / 2, *on ? theme.accent : theme.field, line);
    if (*on) gfx_symbol(b.x + 2, b.y + 2, SYMBOL_CHECK, b.h - 4, theme.accent_text);
    return changed;
}

bool ui_switch(const char *text, bool *on) {
    bool changed;
    uint32_t line;
    Box b = choice(text, on, 40, 22, &changed, &line);
    int edge = b.h * 4 / 22, knob = b.h - 2 * edge;
    outlined(b, theme.radius, *on ? theme.accent : theme.field, line);
    gfx_rect(*on ? b.x + b.w - edge - knob : b.x + edge, b.y + edge, knob, knob, theme.radius / 2, *on ? theme.accent_text : theme.border);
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
    Box knob = {at, b.y + 2, KNOB, b.h - 4};
    if (show_focus(r)) ring(knob, theme.radius / 2);
    gfx_rect(b.x, b.y + b.h / 2 - 2, b.w, 4, theme.radius / 2, theme.border);
    gfx_rect(b.x, b.y + b.h / 2 - 2, at - b.x, 4, theme.radius / 2, theme.accent);
    if (show_focus(r)) gfx_rect(knob.x - 2, knob.y - 2, knob.w + 4, knob.h + 4, theme.radius / 2 + 2, theme.window);
    gfx_rect(knob.x, knob.y, knob.w, knob.h, theme.radius / 2, r.state & (UI_HOVER | UI_DOWN) ? theme.accent_hover : theme.accent);
    return *value != old;
}

bool ui_input(char *text, size_t size, const char *hint) {
    constexpr int EDGE = 12;
    Box b = take(theme.row_height);
    Reaction r = control(b);
    int len = static_cast<int>(strlen(text)), space = b.w - 2 * EDGE;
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
        int target = ui.mouse_x - b.x - EDGE, at = first;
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
    outlined(b, theme.radius, theme.field, focus ? theme.focus : r.state & UI_HOVER ? theme.text : theme.border, focus ? 2 : 1);
    int y = b.y + (b.h - 16 * theme.text_scale) / 2;
    const char *shown = len ? text + first : hint;
    size_t n = strlen(shown);
    while (n && gfx_text_width(shown, n, theme.text_scale) > space + 4) n--;
    gfx_text(b.x + EDGE, y, shown, n, len ? theme.text : theme.faint, theme.text_scale);
    if (focus) gfx_rect(b.x + EDGE + width_of(first, ui.caret), y, 2, 16 * theme.text_scale, 0, theme.focus);
    return entered;
}

static Box show_image(Image *image, int height, const char *name, const char *problem) {
    if (!image || image->w <= 0 || image->h <= 0) {
        uint32_t color = theme.text;
        theme.text = theme.danger;
        ui_label("%s: %s", name, problem);
        theme.text = color;
        return {0, 0, 0, 0};
    }
    bool placed = ui.placed;
    Box room = next_box(0);
    int64_t w = image->w, h = image->h;
    int64_t tall = placed ? room.h : height >= 0 ? height : h, wide = tall * w / h;
    if (wide > room.w) { wide = room.w; tall = wide * h / w; }
    if (wide < 1) wide = 1;
    if (tall < 1) tall = 1;
    Box b = take(static_cast<int>(tall));
    if (placed) { b.x += (b.w - static_cast<int>(wide)) / 2; b.y += (b.h - static_cast<int>(tall)) / 2; }
    b.w = static_cast<int>(wide);
    b.h = static_cast<int>(tall);
    gfx_image(b.x, b.y, image, b.w, b.h);
    return b;
}
Box ui_image(const char *name, int height) {
    const char *problem;
    Image *image = known_image(name, &problem);
    return show_image(image, height, name, problem);
}
Box ui_image(Image *image, int height) { return show_image(image, height, "ui_image", "this picture wasn't loaded"); }

void ui_row(int count) {
    if (ui.row_count && ui.row_at) ui.y += ui.row_height + theme.spacing;       // the last one wasn't full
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
    ui_text(b.x + (b.w - w) / 2, b.y + (b.h - gfx_text_height(scale)) / 2, s, color, scale);
}
void ui_text_cut(Box b, const char *s, uint32_t color) {
    size_t n = strlen(s);
    int y = b.y + (b.h - gfx_text_height()) / 2, dots = gfx_text_width("...", 3);
    if (gfx_text_width(s, n) <= b.w) { gfx_text(b.x, y, s, n, color, 1); return; }
    while (n && gfx_text_width(s, n) + dots > b.w) n--;
    gfx_text(b.x, y, s, n, color, 1);
    gfx_text(b.x + gfx_text_width(s, n), y, "...", 3, color, 1);
}
