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

constexpr int BUTTON = 26;              // the - and x in a title bar
constexpr int SHADOW = 6;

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
Box with_title(const Window *w) { return {w->x, w->y - title_height(w), w->w, w->h + title_height(w)}; }
Box with_frame(const Window *w) {
    if (!w->framed()) return inside(w);
    return {w->x - 1, w->y - title_height(w) - 1, w->w + 1 + SHADOW, w->h + title_height(w) + 1 + SHADOW};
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

void damage_frame(const Window *w) {
    if (!visible(w) || !w->framed()) return;
    Box f = with_frame(w);
    int top = w->y - f.y, bottom = w->y + w->h;
    damage_screen({f.x, f.y, f.w, top});
    damage_screen({f.x, w->y, 1, w->h});
    damage_screen({w->x + w->w, w->y, SHADOW, w->h});
    damage_screen({f.x, bottom - w->spec.radius, f.w, w->spec.radius + SHADOW});
}

void damage_whole(const Window *w) {
    if (!visible(w)) return;
    if (!w->framed()) { damage_screen(inside(w)); return; }
    damage(w, {0, 0, w->w, w->h});
    damage_frame(w);
}

// ---- drawing ----

void clip(Box b) { gfx_clip(b.x, b.y, b.w, b.h); }

void draw_frame(const Window *w, Box part) {
    const WindowSpec &s = w->spec;
    int top = w->y - s.title_height, all = w->h + s.title_height;
    uint32_t color = w == focused ? s.title_color : mix(s.title_color, 0x808890, 110);
    uint32_t text = w == focused ? s.title_text : mix(s.title_text, color, 90);
    auto rim = [&](Box b) {
        b = common(b, part);
        if (empty(b)) return;
        clip(b);
        gfx_rect(w->x + 4, top + 4, w->w + 2, all + 2, s.radius + 1, s.shadow);
        gfx_rect(w->x - 1, top - 1, w->w + 2, all + 2, s.radius + 1, color);
    };
    Box f = with_frame(w);
    int low = w->y + w->h - s.radius;
    rim({f.x, f.y, f.w, w->y - f.y});
    rim({f.x, w->y, 1, low - w->y});
    rim({w->x + w->w, w->y, SHADOW, low - w->y});
    rim({f.x, low, f.w, f.y + f.h - low});

    int middle = top + (s.title_height - 16) / 2;
    Box title = common({w->x, top, w->w - 2 * BUTTON, s.title_height}, part);
    if (!empty(title)) {
        clip(title);
        gfx_font(FONT_BOLD);
        gfx_text(w->x + 8, middle, s.title, strlen(s.title), text, 1);
        gfx_font(FONT_SANS);
    }
    Box buttons = common({w->x + w->w - 2 * BUTTON, top, 2 * BUTTON, s.title_height}, part);
    if (!empty(buttons)) {
        clip(buttons);
        gfx_rect(w->x + w->w - 2 * BUTTON + 9, middle + 9, 9, 1, 0, text);
        gfx_text(w->x + w->w - 18, middle, "x", 1, text, 1);
    }
}

// How many pixels a round corner takes off the end of a row `up` pixels from the bottom.
int corner(int radius, int up) {
    int dy = radius - up, inset = 0;
    if (dy <= 0) return 0;
    while (inset < radius && (radius - inset) * (radius - inset) + dy * dy > radius * radius) inset++;
    return inset;
}

void draw_inside(const Window *w, Box part) {
    Box b = common(inside(w), part);
    for (int y = b.y; y < b.y + b.h; y++) {
        int cut = w->framed() ? corner(w->spec.radius, w->y + w->h - 1 - y) : 0;
        int left = imax(b.x, w->x + cut), right = imin(b.x + b.w, w->x + w->w - cut);
        if (right <= left) continue;
        memcpy(scene + y * width + left, w->pixels + (y - w->y) * w->w + (left - w->x), static_cast<size_t>(right - left) * 4);
    }
}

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
    if (!empty(strip)) draw_inside(desktop(), strip);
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
    w->x = imax(80 - w->w, imin(width - 80, w->x));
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
    if (at(dock(), x, y)) return desktop();
    for (int i = count - 1; i >= 0; i--) if (visible(order[i]) && at(with_title(order[i]), x, y)) return order[i];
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
        if (x) damage_frame(x);                                  // it's a different colour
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
    win->spec = {-1, -1, w, h, 0, 0x2A2F3A, 0xD7DAE0, 0x101820, 26, 8, 0, ""};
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

    if (pressed) {
        Window *w = window_at(mouse_x, mouse_y);
        if (w) {
            if (w->framed() && mouse_y < w->y) {
                int from_right = w->x + w->w - mouse_x;
                ignoring = true;
                if (from_right <= BUTTON) { ask_to_close(w); return; }
                if (from_right <= 2 * BUTTON) { minimize(w); return; }
                dragged = w;
                drag_x = mouse_x - w->x;
                drag_y = mouse_y - w->y;
            } else grabbed = w;
            // The dock works on whichever window has the keyboard, so clicking it doesn't change that.
            if (!at(dock(), mouse_x, mouse_y)) focus(w);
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
        // So that a button doesn't stay lit after the mouse has left.
        if (hovered && hovered != w) send(hovered, {Event::MOUSE, 0, mouse_x - hovered->x, mouse_y - hovered->y, 0, 0});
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
