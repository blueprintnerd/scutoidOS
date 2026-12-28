#include "console.h"

// The windows. Each program draws in memory it shares with us; we keep them in
// order, put a frame around them, and draw whatever changed: first into `scene`,
// then from there to the real screen, so nothing half-drawn is ever visible.

int width, height;
Window *focused;

namespace {

uint32_t *screen;                       // the real one
int stride;
int rshift, gshift, bshift;
uint32_t *scene;                        // what it should look like, without the mouse pointer
uint32_t *shown;                        // what it does look like

constexpr int MAX_WINDOWS = 64;
Window windows[MAX_WINDOWS];
Window *order[MAX_WINDOWS];             // from back to front
int count;
int next_id = 1;

int mouse_x, mouse_y, mouse_buttons;
Window *grabbed;                        // the mouse was pressed in it, so it gets everything until that's let go
Window *hovered;                        // the last one told about the mouse
Window *dragged;
int drag_x, drag_y;
bool ignoring;                          // a press on a title bar isn't for any program

constexpr int BUTTON = 26, GAP = 8;     // the - and x in a title
constexpr int RAIL = 3;                 // the line under the title, as wide as the window
constexpr int ICON = 15;
// How far a shadow reaches. It's blurred, and a little lower than the window.
constexpr int SHADOW = 18, SHADOW_DOWN = 5, SHADOW_BLUR = 21;
constexpr uint32_t PINE = 0x0B3B36, OTHER = 0xD3DFDB, OTHER_TEXT = 0x435550;       // from the brand kit

enum TitleButton { NO_BUTTON, MINIMIZE, CLOSE };
Window *hot;                            // the mouse is over this one's
TitleButton hot_button;

int imax(int a, int b) { return a > b ? a : b; }
int imin(int a, int b) { return a < b ? a : b; }
Box common(Box a, Box b) {
    int x = imax(a.x, b.x), y = imax(a.y, b.y);
    return {x, y, imin(a.x + a.w, b.x + b.w) - x, imin(a.y + a.h, b.y + b.h) - y};
}
bool empty(Box b) { return b.w <= 0 || b.h <= 0; }
bool within(Box a, Box b) { return a.x >= b.x && a.y >= b.y && a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h; }
bool at(Box b, int x, int y) { return x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h; }

bool visible(const Window *w) { return w->pixels && !w->minimized; }
int layer(const Window *w) { return w->terminal == main_terminal ? 0 : w->spec.flags & WINDOW_DESKTOP ? 1 : 2; }
int title_height(const Window *w) { return w->framed() ? w->spec.title_height : 0; }
Box inside(const Window *w) { return {w->x, w->y, w->w, w->h}; }

// The title is a tab that's only as wide as it needs to be, and slopes down to the rail.
struct Tab {
    int top, h;                         // without the rail
    int bar, all;                       // how wide, without and with the slope
    int title_x, letters;               // how many letters of the title fit
    bool dots;                          // not all of them
    int minimize, close;                // where the buttons are, from the left
};
Tab tab_of(const Window *w) {
    Tab t = {};
    t.h = w->spec.title_height - RAIL;
    t.top = w->y - w->spec.title_height;
    t.title_x = 12 + ICON + GAP;
    int slope = gfx_step_width(t.h), others = t.title_x + 12 + GAP + BUTTON + GAP + BUTTON;
    int room = imax(0, w->w - slope - others), n = static_cast<int>(strlen(w->spec.title));
    gfx_font(FONT_DISPLAY, 14);
    auto wide = [&](int letters) { return gfx_text_width(w->spec.title, static_cast<size_t>(letters)); };
    int title = wide(n);
    if (title > room) {
        t.dots = true;
        int dots = gfx_text_width("...", 3);
        while (n && wide(n) + dots > room) n--;
        title = n ? wide(n) + dots : 0;
    }
    gfx_font(FONT_SANS);
    t.letters = n;
    t.bar = others + title;
    t.all = t.bar + slope;
    t.close = t.bar - BUTTON;
    t.minimize = t.close - GAP - BUTTON;
    return t;
}
bool on_title(const Window *w, int x, int y) {
    if (!w->framed() || y < w->y - w->spec.title_height || y >= w->y || x < w->x) return false;
    Tab t = tab_of(w);
    if (y >= t.top + t.h) return x < w->x + imax(w->w, t.all);
    return x < w->x + t.bar + gfx_step_edge(y - t.top, t.h);
}
TitleButton button_at(const Window *w, int x, int y) {
    if (!on_title(w, x, y)) return NO_BUTTON;
    Tab t = tab_of(w);
    x -= w->x;
    if (x >= t.close) return x < t.close + BUTTON ? CLOSE : NO_BUTTON;
    return x >= t.minimize && x < t.minimize + BUTTON ? MINIMIZE : NO_BUTTON;
}
Box with_frame(const Window *w) {
    if (!w->framed()) return inside(w);
    int up = title_height(w) + SHADOW_BLUR - SHADOW_DOWN;
    return {w->x - SHADOW, w->y - up, imax(w->w, tab_of(w).all) + 2 * SHADOW, w->h + up + SHADOW_BLUR + SHADOW_DOWN};
}

// Is this part of the screen filled by the window, with nothing behind it showing?
bool covers(const Window *w, Box b) {
    Box solid = inside(w);
    if (w->framed()) solid.h -= w->spec.radius;         // the bottom corners are round
    return visible(w) && within(b, solid);
}

Window *desktop() {
    for (int i = 0; i < count; i++) if (layer(order[i]) == 1 && visible(order[i])) return order[i];
    return nullptr;
}
// The strip of the desktop that stays in front, unless something is fullscreen.
Box dock() {
    Window *d = desktop();
    if (!d || !d->spec.dock) return {};
    for (int i = count - 1; i >= 0; i--) {
        if (!visible(order[i])) continue;
        if (layer(order[i]) == 2 && !order[i]->framed()) return {};
        break;
    }
    return {0, height - d->spec.dock, width, d->spec.dock};
}

// ---- what needs drawing again ----

constexpr int MAX_DAMAGE = 48;
Box damaged[MAX_DAMAGE];
int damage_count;

void damage_screen(Box b) {
    b = common(b, {0, 0, width, height});
    if (empty(b)) return;
    for (int i = 0; i < damage_count; i++) {
        Box &d = damaged[i];
        if (within(b, d)) return;
        int x = imin(b.x, d.x), y = imin(b.y, d.y);
        Box both = {x, y, imax(b.x + b.w, d.x + d.w) - x, imax(b.y + b.h, d.y + d.h) - y};
        // Join them if that hardly adds anything, or there's no room.
        if (both.w * both.h <= b.w * b.h + d.w * d.h || (i == MAX_DAMAGE - 1)) { d = both; return; }
    }
    damaged[damage_count++] = b;
}

// The same, unless a window in front hides it anyway.
void damage_behind(const Window *w, Box b) {
    b = common(b, {0, 0, width, height});
    if (empty(b)) return;
    for (int i = count - 1; i >= 0 && order[i] != w; i--) if (covers(order[i], b)) return;
    damage_screen(b);
}

void damage_title(const Window *w) {
    if (visible(w) && w->framed()) damage_screen({w->x, w->y - title_height(w), imax(w->w, tab_of(w).all) + 1, title_height(w)});
}

void damage_frame(const Window *w) {
    if (!visible(w) || !w->framed()) return;
    Box f = with_frame(w);
    int bottom = w->y + w->h - w->spec.radius, right = w->x + w->w;
    damage_screen({f.x, f.y, f.w, w->y - f.y});
    damage_screen({f.x, w->y, w->x - f.x, w->h});
    damage_screen({right, w->y, f.x + f.w - right, w->h});
    damage_screen({f.x, bottom, f.w, f.y + f.h - bottom});
}

void damage_whole(const Window *w) {
    if (!visible(w)) return;
    if (!w->framed()) { damage_screen(inside(w)); return; }
    damage(w, {0, 0, w->w, w->h});
    damage_frame(w);
}

// ---- drawing ----

void clip(Box b) { gfx_clip(b.x, b.y, b.w, b.h); }

// How much of a shadow there is this many pixels past its edge, from 0 to 256: the edge, blurred.
int past(int pixels) {
    static constexpr uint16_t blur[2 * SHADOW_BLUR] = {
    0, 1, 1, 2, 2, 3, 5, 7, 9, 13, 17, 22, 29, 36, 45, 55, 67, 79, 92, 106, 121,
    135, 150, 164, 177, 189, 201, 211, 220, 227, 234, 239, 243, 247, 249, 251, 253, 254, 254, 255, 255, 256};
    return pixels < -SHADOW_BLUR ? 0 : pixels >= SHADOW_BLUR ? 256 : blur[pixels + SHADOW_BLUR];
}

// The shadow follows the slope: it's the window's, plus those of a few strips that make up the tab.
void draw_shadow(const Window *w, const Tab &t, Box part) {
    constexpr int STRIPS = 5, DARK = 82;            // of 255
    struct { int y0, y1, x1; } strips[STRIPS + 1];
    for (int i = 0; i < STRIPS; i++) {
        int from = t.h * i / STRIPS, to = t.h * (i + 1) / STRIPS;
        strips[i] = {t.top + from, t.top + to, w->x + t.bar + gfx_step_edge((from + to) / 2, t.h)};
    }
    strips[STRIPS] = {w->y - RAIL, w->y + w->h, w->x + w->w};
    Box b = common(with_frame(w), part);
    int low = w->y + w->h - w->spec.radius;
    for (int y = b.y; y < b.y + b.h; y++) {
        int row[STRIPS + 1], any = 0;
        for (int i = 0; i <= STRIPS; i++)
            any |= row[i] = past(y - SHADOW_DOWN - strips[i].y0) - past(y - SHADOW_DOWN - strips[i].y1);
        if (!any) continue;
        // The window itself covers the middle, apart from its round corners.
        int round = y < low ? 0 : w->spec.radius;
        bool beside = y >= w->y && y < w->y + w->h;
        uint32_t *line = scene + y * width;
        for (int x = b.x; x < b.x + b.w; x++) {
            if (beside && x >= w->x + round && x < w->x + w->w - round) { x = w->x + w->w - round - 1; continue; }
            int left = past(x - w->x), sum = 0;
            for (int i = 0; i <= STRIPS; i++) if (row[i]) sum += row[i] * (left - past(x - strips[i].x1));
            if (sum > 65536) sum = 65536;
            line[x] = mix(line[x], w->spec.shadow, static_cast<uint32_t>(sum * DARK >> 16));
        }
    }
}

void draw_frame(const Window *w, Box part) {
    Tab t = tab_of(w);
    draw_shadow(w, t, part);
    part = common({w->x, t.top, imax(w->w, t.all) + 1, w->spec.title_height}, part);
    if (empty(part)) return;
    clip(part);
    uint32_t color = w == focused ? w->spec.title_color : OTHER, text = w == focused ? w->spec.title_text : OTHER_TEXT;
    gfx_step(w->x, t.top, t.bar, t.h, imin(w->spec.radius, t.h / 2), color);
    gfx_rect(w->x, t.top + t.h, imax(w->w, t.all), RAIL, 0, color);
    gfx_symbol(w->x + 12, t.top + (t.h - ICON) / 2, w->terminal ? SYMBOL_TERMINAL : SYMBOL_WINDOW, ICON, text);
    gfx_font(FONT_DISPLAY, 14);
    int x = w->x + t.title_x, y = t.top + (t.h - gfx_text_height()) / 2;
    auto letters = static_cast<size_t>(t.letters);
    gfx_text(x, y, w->spec.title, letters, text, 1);
    if (t.dots && letters) gfx_text(x + gfx_text_width(w->spec.title, letters), y, "...", 3, text, 1);
    gfx_font(FONT_SANS);
    constexpr TitleButton buttons[] = {MINIMIZE, CLOSE};
    for (TitleButton button : buttons) {
        int left = w->x + (button == CLOSE ? t.close : t.minimize), top = t.top + (t.h - BUTTON) / 2;
        bool over = w == hot && button == hot_button;
        if (over) gfx_rect(left, top, BUTTON, BUTTON, 2, PINE);
        gfx_symbol(left + 7, top + 7, button == CLOSE ? SYMBOL_CLOSE : SYMBOL_MINIMIZE, 12, over ? 0xFFFFFF : text);
    }
}

void draw_inside(const Window *w, Box part) {
    Box b = common(inside(w), part);
    int r = w->framed() ? w->spec.radius : 0, low = w->y + w->h - r;
    for (int y = b.y; y < b.y + b.h; y++) {
        uint32_t *to = scene + y * width;
        const uint32_t *from = w->pixels + (y - w->y) * w->w - w->x;
        int left = b.x, right = b.x + b.w;
        if (y >= low) {                             // the bottom corners are round
            auto corner = [&](int x, double dx) {
                double dy = y - low + 0.5, in = r - square_root(dx * dx + dy * dy) + 0.5;
                if (in > 0) to[x] = mix(to[x], from[x], in >= 1 ? 255 : static_cast<uint32_t>(in * 255));
            };
            for (; left < right && left < w->x + r; left++) corner(left, w->x + r - left - 0.5);
            for (; right > left && right > w->x + w->w - r; right--) corner(right - 1, right - 1 - (w->x + w->w - r) + 0.5);
        }
        memcpy(to + left, from + left, static_cast<size_t>(right - left) * 4);
    }
}

void draw_dock(const Window *w, Box part) {
    for (int y = part.y; y < part.y + part.h; y++)
        for (int x = part.x; x < part.x + part.w; x++) {
            uint32_t c = w->pixels[y * w->w + x];
            if (!(c & SEE_THROUGH)) scene[y * width + x] = c;
        }
}
bool on_dock(int x, int y) { return at(dock(), x, y) && !(desktop()->pixels[y * width + x] & SEE_THROUGH); }

void compose(Box b) {
    int from = 0;
    for (int i = count - 1; i > 0; i--) if (covers(order[i], b)) { from = i; break; }
    for (int i = from; i < count; i++) {
        Window *w = order[i];
        if (!visible(w) || empty(common(with_frame(w), b))) continue;
        if (w->framed()) draw_frame(w, b);
        draw_inside(w, b);
    }
    Box strip = common(dock(), b);
    if (!empty(strip)) draw_dock(desktop(), strip);
}

constexpr int CURSOR_W = 11, CURSOR_H = 17;
constexpr const char *cursor_art[CURSOR_H] = {
    "X          ", "XX         ", "X.X        ", "X..X       ", "X...X      ", "X....X     ",
    "X.....X    ", "X......X   ", "X.......X  ", "X........X ", "X.....XXXXX", "X..X..X    ",
    "X.X X..X   ", "XX  X..X   ", "X    X..X  ", "     X..X  ", "      XX   ",
};
Window *window_at(int x, int y);
bool pointer_shown;

bool pointer_wanted() {
    bool any = false;                   // with only the terminal, there's nothing to point at
    for (int i = 0; i < count; i++) if (layer(order[i]) && visible(order[i])) any = true;
    Window *w = any ? window_at(mouse_x, mouse_y) : nullptr;
    if (w && w == focused && w->spec.flags & WINDOW_GAME_KEYS && at(inside(w), mouse_x, mouse_y)) return w->spec.flags & WINDOW_CURSOR;
    return any && (!w || w->framed() || w->terminal || w->spec.flags & WINDOW_CURSOR);
}

// Writing to the screen is far slower than to ordinary memory, so only write what's
// different from what's there: usually very little.
void present_row(int x, int y, int n) {
    const uint32_t *from = scene + y * width + x;
    uint32_t *had = shown + y * width + x;
    int first = 0, last = n;
    while (first < n && from[first] == had[first]) first++;
    if (first == n) return;
    while (from[last - 1] == had[last - 1]) last--;
    memcpy(had + first, from + first, static_cast<size_t>(last - first) * 4);
    uint32_t *to = screen + y * stride + x;
    int i = first;
    if (rshift == 16 && gshift == 8 && bshift == 0) {
        using Four [[gnu::vector_size(16), gnu::aligned(4), gnu::may_alias]] = uint32_t;
        for (; i + 4 <= last; i += 4) *reinterpret_cast<volatile Four *>(to + i) = *reinterpret_cast<const Four *>(from + i);
    }
    for (; i < last; i++)
        to[i] = ((from[i] >> 16) & 255) << rshift | ((from[i] >> 8) & 255) << gshift | (from[i] & 255) << bshift;
}

// Copies part of the scene to the screen, with the mouse pointer on top.
void present(Box b) {
    b = common(b, {0, 0, width, height});
    if (empty(b)) return;
    static uint32_t saved[CURSOR_W * CURSOR_H];
    Box p = common({mouse_x, mouse_y, CURSOR_W, CURSOR_H}, {0, 0, width, height});
    bool pointer = pointer_shown && !empty(common(p, b));
    if (pointer)
        for (int y = 0; y < p.h; y++)
            for (int x = 0; x < p.w; x++) {
                uint32_t &d = scene[(p.y + y) * width + p.x + x];
                saved[y * CURSOR_W + x] = d;
                char c = cursor_art[y][x];
                if (c != ' ') d = c == 'X' ? 0x000000 : 0xffffff;
            }
    for (int y = b.y; y < b.y + b.h; y++) present_row(b.x, y, b.w);
    if (pointer)
        for (int y = 0; y < p.h; y++)
            for (int x = 0; x < p.w; x++) scene[(p.y + y) * width + p.x + x] = saved[y * CURSOR_W + x];
}

// ---- order ----

int position(const Window *w) {
    for (int i = 0; i < count; i++) if (order[i] == w) return i;
    return -1;
}

void take_out(Window *w) {
    int i = position(w);
    if (i < 0) return;
    for (count--; i < count; i++) order[i] = order[i + 1];
}

void put_at(Window *w, int i) {
    for (int j = count++; j > i; j--) order[j] = order[j - 1];
    order[i] = w;
}

// In front of everything in its layer.
void raise(Window *w) {
    if (position(w) == count - 1) return;
    take_out(w);
    int i = count;
    while (i > 0 && layer(order[i - 1]) > layer(w)) i--;
    put_at(w, i);
    damage_whole(w);
}

// The dock comes and goes with fullscreen windows.
Box last_dock;
void check_dock() {
    Box d = dock();
    if (d.h == last_dock.h) return;
    damage_screen(d.h > last_dock.h ? d : last_dock);
    last_dock = d;
}

void list_changed() {
    check_dock();
    Window *d = desktop();
    Client *c = d ? find_client(d->owner) : nullptr;
    if (c) c->events.push({Event::WINDOWS, 0, 0, 0, 0, d->id});
}

void focus_next() {
    focused = nullptr;
    for (int i = count - 1; i >= 0; i--) if (visible(order[i])) { focus(order[i]); return; }
}

// ---- opening, moving and closing ----

void keep_reachable(Window *w) {
    if (!w->framed()) { w->x = w->y = 0; return; }
    int low = height - dock().h;
    w->x = imax(80 - tab_of(w).bar, imin(width - 80, w->x));        // so that you can still get at the title
    w->y = imax(title_height(w), imin(low - 4, w->y));
}

void place(Window *w) {
    w->x = w->spec.x;
    w->y = w->spec.y;
    if (w->framed() && w->x < 0 && w->y < 0) {
        int room = height - dock().h;
        w->x = (width - w->w) / 2;
        w->y = imax((room - w->h + title_height(w)) / 2, title_height(w));
        // Not exactly on top of another one.
        for (int i = 0; i < count; i++) {
            Window *o = order[i];
            if (o == w || !visible(o) || o->x != w->x || o->y - title_height(o) != w->y - title_height(w)) continue;
            w->x += 30;
            w->y += 30;
            i = -1;
            if (w->x > width - 100 || w->y > room - 60) break;
        }
    }
    keep_reachable(w);
}

void tidy(WindowSpec &s) {
    s.title[sizeof s.title - 1] = '\0';
    for (char *c = s.title; *c; c++) if (*c > 0 && *c < 32) *c = ' ';
    s.title_height = imax(18, imin(100, s.title_height));
    s.radius = imax(0, imin(40, s.radius));
    if (s.radius > s.h / 2) s.radius = imax(0, s.h / 2);
    s.dock = s.flags & WINDOW_DESKTOP ? imax(0, imin(height / 2, s.dock)) : 0;
    if (s.flags & (WINDOW_FULLSCREEN | WINDOW_DESKTOP)) { s.w = width; s.h = height; }
}

int64_t share(int pid, int w, int h, uint32_t **pixels) {
    void *address;
    int64_t id = syscall(SYS_SHM_CREATE, static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4, as_arg(&address));
    if (id < 0) return id;
    syscall(SYS_SHM_SHARE, static_cast<uint64_t>(id), static_cast<uint64_t>(pid));
    *pixels = static_cast<uint32_t *>(address);
    return id;
}

void let_go(const Window *w, uint32_t *pixels) {
    if (!pixels) return;
    if (w->terminal) kfree(pixels);
    else syscall(SYS_SHM_UNMAP, as_arg(pixels));
}

Window *new_window(int wanted) {
    if (wanted < 1 || wanted > 1000000 || find_window(wanted)) wanted = next_id;
    for (Window &w : windows) {
        if (w.id) continue;
        w = {};
        w.id = wanted;
        if (wanted >= next_id) next_id = wanted + 1;
        return &w;
    }
    return nullptr;
}

// Its picture is ready: put it on the screen.
void show(Window *w) {
    bool first = !w->pixels;
    if (!first) damage_whole(w);
    let_go(w, w->pixels);
    w->pixels = w->next;
    w->w = w->next_w;
    w->h = w->next_h;
    w->next = nullptr;
    if (first) {
        put_at(w, count);
        place(w);
        raise(w);
        focus(w);
        list_changed();
    } else keep_reachable(w);
    damage_whole(w);
}

bool good_size(const WindowSpec &s) { return s.w > 0 && s.h > 0 && s.w <= 8192 && s.h <= 8192; }

void send(Window *w, Event e) {
    Client *c = w->owner ? find_client(w->owner) : nullptr;
    e.window = w->id;
    if (c) c->events.push(e);
}

void ask_to_close(Window *w) {
    if (w->terminal) { terminal_close(w->terminal); return; }
    Client *c = find_client(w->owner);
    if (!c) return;
    // If it hasn't even looked at the last time we asked, it's stuck.
    for (unsigned i = c->events.tail; i != c->events.head; i++) {
        const Event &e = c->events.events[i % Queue::SIZE];
        if (e.type == Event::CLOSE && e.window == w->id) { syscall(SYS_KILL, static_cast<uint64_t>(w->owner)); return; }
    }
    send(w, {Event::CLOSE, 0, 0, 0, 0, 0});
}

void minimize(Window *w) {
    if (w->minimized || layer(w) < 2) return;
    damage_whole(w);
    w->minimized = true;
    if (w == focused) focus_next();
    list_changed();
}

Window *window_at(int x, int y) {
    if (on_dock(x, y)) return desktop();
    for (int i = count - 1; i >= 0; i--)
        if (visible(order[i]) && (at(inside(order[i]), x, y) || on_title(order[i], x, y))) return order[i];
    return nullptr;
}

}

Window *find_window(int id) {
    for (Window &w : windows) if (w.id && w.id == id) return &w;
    return nullptr;
}

// The windows someone could switch to, oldest first.
Window *next_window_after(int id) {
    Window *best = nullptr;
    for (Window &w : windows)
        if (w.id > id && w.pixels && layer(&w) == 2 && (!best || w.id < best->id)) best = &w;
    return best;
}

void focus(Window *w) {
    bool back = w->minimized;
    w->minimized = false;
    if (layer(w) == 2) raise(w);
    else
        // Something fullscreen would hide it.
        for (int i = 0; i < count; i++) if (layer(order[i]) == 2 && !order[i]->framed() && visible(order[i])) {
            damage_whole(order[i]);
            order[i]->minimized = true;
        }
    if (back) damage_whole(w);
    if (w == focused) { if (back) list_changed(); return; }
    Window *old = focused;
    focused = w;
    Window *both[] = {old, w};
    for (Window *x : both) {
        if (x) damage_title(x);                                  // it's a different colour
        if (x && x->terminal) x->terminal->dirty = true;        // its cursor shows whether it has the keyboard
    }
    list_changed();
}

void switch_window() {
    Window *bottom = desktop() ? desktop() : main_terminal->window;
    Window *w = next_window_after(focused && layer(focused) == 2 ? focused->id : 0);
    if (!w) w = bottom;
    if (w) focus(w);
}

int64_t window_open(Client *c, int wanted, const WindowSpec &asked, int64_t *memory) {
    WindowSpec spec = asked;
    tidy(spec);
    if (!width || !good_size(spec)) return E_INVALID;
    if ((spec.flags & WINDOW_DESKTOP) && desktop()) return E_BUSY;
    Window *w = new_window(wanted);
    if (!w) return E_NO_MEMORY;
    *memory = share(c->pid, spec.w, spec.h, &w->next);
    if (*memory < 0) { w->id = 0; return *memory; }
    w->owner = c->pid;
    w->spec = spec;
    w->next_w = spec.w;
    w->next_h = spec.h;
    return w->id;
}

int64_t window_change(int pid, int id, const WindowSpec &asked, int64_t *memory) {
    Window *w = find_window(id);
    if (!w || w->owner != pid) return E_DENIED;
    WindowSpec spec = asked;
    spec.flags = (spec.flags & ~uint32_t{WINDOW_DESKTOP}) | (w->spec.flags & WINDOW_DESKTOP);      // that can't change
    tidy(spec);
    if (!good_size(spec)) return E_INVALID;
    if (spec.w != w->spec.w || spec.h != w->spec.h) {
        uint32_t *pixels;
        *memory = share(pid, spec.w, spec.h, &pixels);
        if (*memory < 0) return *memory;
        let_go(w, w->next);
        w->next = pixels;
        w->next_w = spec.w;
        w->next_h = spec.h;
    }
    bool moved = spec.x != w->spec.x || spec.y != w->spec.y || ((spec.flags ^ w->spec.flags) & WINDOW_FULLSCREEN);
    if (visible(w)) damage_whole(w);
    bool listed = strcmp(spec.title, w->spec.title) || spec.title_color != w->spec.title_color;
    w->spec = spec;
    if (moved && w->pixels) place(w);
    if (visible(w)) damage_whole(w);
    if (listed) list_changed();
    else check_dock();
    return 0;
}

int64_t window_flush(int pid, int id, Box changed) {
    Window *w = find_window(id);
    if (!w || w->owner != pid) return E_DENIED;
    if (w->next) show(w);
    else damage(w, changed);
    return 0;
}

void show_unshown(int pid) {
    for (Window &w : windows) if (w.id && w.owner == pid && !w.pixels) show(&w);
}

Window *open_terminal_window(Terminal *t, int w, int h, bool in_front) {
    Window *win = new_window(0);
    auto *pixels = static_cast<uint32_t *>(win ? kmalloc(static_cast<size_t>(w) * static_cast<size_t>(h) * 4) : nullptr);
    if (!pixels) { if (win) win->id = 0; return nullptr; }
    win->terminal = t;
    win->pixels = pixels;
    win->w = w;
    win->h = h;
    win->spec = {-1, -1, w, h, 0, 0xD3AC69, 0x15201D, 0x041C19, 37, 8, 0, ""};
    if (t == main_terminal) win->spec.flags = WINDOW_FULLSCREEN;
    ksnprintf(win->spec.title, sizeof win->spec.title, "%s", t->title);
    t->window = win;                    // focus() looks at it
    Window *front = focused;
    put_at(win, count);
    place(win);
    if (in_front || !front || layer(front) < 2) { raise(win); focus(win); }
    else {
        take_out(win);
        put_at(win, position(front));
    }
    damage_whole(win);
    list_changed();
    return win;
}

void window_close(Window *w) {
    bool was_focused = w == focused, was_listed = w->pixels;
    damage_whole(w);
    take_out(w);
    let_go(w, w->pixels);
    let_go(w, w->next);
    if (w->terminal) w->terminal->window = nullptr;
    if (grabbed == w) { grabbed = nullptr; ignoring = mouse_buttons; }
    if (hovered == w) hovered = nullptr;
    if (dragged == w) dragged = nullptr;
    if (hot == w) hot = nullptr;
    if (Client *c = w->owner ? find_client(w->owner) : nullptr) {
        // What was meant for it isn't for the program's other windows.
        Queue left = c->events;
        c->events.head = c->events.tail = 0;
        for (unsigned i = left.tail; i != left.head; i++)
            if (left.events[i % Queue::SIZE].window != w->id) c->events.push(left.events[i % Queue::SIZE]);
    }
    w->id = 0;
    w->pixels = w->next = nullptr;
    if (was_focused) focus_next();
    if (was_listed) list_changed();
}

void windows_close_all(int pid) {
    for (Window &w : windows) if (w.id && w.owner == pid) window_close(&w);
}

bool has_window(const Client *c) {
    for (Window &w : windows) if (w.id && w.owner == c->pid) return true;
    return false;
}

void window_action(Window *w, int64_t action) {
    if (!w->pixels) return;
    if (action == WINDOW_FOCUS) focus(w);
    else if (action == WINDOW_MINIMIZE) minimize(w);
    else if (action == WINDOW_CLOSE) ask_to_close(w);
}

void damage(const Window *w, Box part) {
    if (!visible(w)) return;
    Box b = common({w->x + part.x, w->y + part.y, part.w, part.h}, inside(w));
    if (empty(b)) return;
    // The dock is in front of everything, even of what's behind it.
    if (layer(w) == 1) damage_screen(common(b, dock()));
    int low = w->y + w->h - (w->framed() ? w->spec.radius : 0);
    // Apart from the rows with round corners, so the rest is quick to draw.
    if (b.y < low) damage_behind(w, {b.x, b.y, b.w, imin(b.y + b.h, low) - b.y});
    if (b.y + b.h > low) damage_behind(w, {b.x, imax(b.y, low), b.w, b.y + b.h - imax(b.y, low)});
}

bool screen_changed() { return damage_count; }

bool update_screen() {
    if (!scene) return false;
    bool any = terminals_draw();
    bool pointer = pointer_wanted();
    if (pointer != pointer_shown) {
        pointer_shown = pointer;
        damage_screen({mouse_x, mouse_y, CURSOR_W, CURSOR_H});
    }
    if (!damage_count) return any;
    gfx_target(scene, width, height);
    for (int i = 0; i < damage_count; i++) {
        compose(damaged[i]);
        present(damaged[i]);
    }
    damage_count = 0;
    return true;
}

void mouse_moved(int dx, int dy, int buttons) {
    if (!scene) return;
    Box old = {mouse_x, mouse_y, CURSOR_W, CURSOR_H};
    mouse_x = imax(0, imin(width - 1, mouse_x + dx));
    mouse_y = imax(0, imin(height - 1, mouse_y + dy));
    if (pointer_shown && (dx || dy)) {
        // Straight away, whatever else is waiting to be drawn.
        present(old);
        present({mouse_x, mouse_y, CURSOR_W, CURSOR_H});
    }
    bool pressed = buttons && !mouse_buttons;
    mouse_buttons = buttons;

    Window *under = grabbed || dragged ? nullptr : window_at(mouse_x, mouse_y);
    TitleButton button = under ? button_at(under, mouse_x, mouse_y) : NO_BUTTON;
    if (!button) under = nullptr;
    if (under != hot || button != hot_button) {
        if (hot) damage_title(hot);
        if (under) damage_title(under);
        hot = under;
        hot_button = button;
    }

    if (pressed) {
        Window *w = window_at(mouse_x, mouse_y);
        if (w) {
            if (w->framed() && mouse_y < w->y) {
                TitleButton button = button_at(w, mouse_x, mouse_y);
                ignoring = true;
                if (button == CLOSE) { ask_to_close(w); return; }
                if (button == MINIMIZE) { minimize(w); return; }
                dragged = w;
                drag_x = mouse_x - w->x;
                drag_y = mouse_y - w->y;
            } else grabbed = w;
            // The dock works on whichever window has the keyboard, so clicking it doesn't change that.
            if (!on_dock(mouse_x, mouse_y)) focus(w);
        }
    }
    if (dragged) {
        Window *w = dragged;
        int x = w->x, y = w->y;
        w->x = mouse_x - drag_x;
        w->y = mouse_y - drag_y;
        keep_reachable(w);
        if (w->x != x || w->y != y) {
            int new_x = w->x, new_y = w->y;
            w->x = x; w->y = y;
            damage_whole(w);
            w->x = new_x; w->y = new_y;
            damage_whole(w);
        }
    } else if (!ignoring) {
        Window *w = grabbed ? grabbed : window_at(mouse_x, mouse_y);
        // So that a button doesn't stay lit after the mouse has left, or something in front is under it.
        if (hovered && hovered != w) send(hovered, {Event::MOUSE, 0, -1, -1, 0, 0});
        hovered = w;
        if (w) {
            Event e = {Event::MOUSE, 0, mouse_x - w->x, mouse_y - w->y, buttons, 0};
            // Over a title bar, or something in front: outside, as far as the program can tell.
            send(w, e);
        }
    }
    if (!buttons) { grabbed = dragged = nullptr; ignoring = false; }
}

void mouse_where(int id, int64_t *x, int64_t *y) {
    Window *w = id ? find_window(id) : nullptr;
    *x = mouse_x - (w ? w->x : 0);
    *y = mouse_y - (w ? w->y : 0);
}

void windows_start() {
    SystemInfo i = sys_info();
    if (!i.fb_address) return;
    int64_t address = syscall(SYS_MAP_PHYS, i.fb_address, uint64_t{i.fb_pitch} * i.fb_height);
    if (address < 0) return;
    scene = static_cast<uint32_t *>(kmalloc(size_t{i.fb_width} * i.fb_height * 4));
    shown = static_cast<uint32_t *>(kmalloc(size_t{i.fb_width} * i.fb_height * 4));
    if (!scene || !shown) { scene = nullptr; return; }
    memset(scene, 0, size_t{i.fb_width} * i.fb_height * 4);
    memset(shown, 0xFF, size_t{i.fb_width} * i.fb_height * 4);      // no colour is this, so everything gets written
    screen = reinterpret_cast<uint32_t *>(address);
    width = static_cast<int>(i.fb_width);
    height = static_cast<int>(i.fb_height);
    stride = static_cast<int>(i.fb_pitch / 4);
    rshift = i.fb_red_shift;
    gshift = i.fb_green_shift;
    bshift = i.fb_blue_shift;
    mouse_x = width / 2;
    mouse_y = height / 2;
}
