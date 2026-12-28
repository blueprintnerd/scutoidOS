#include "abi.h"
#include "interp.h"
#include "scone.h"
#include "embedded.h"
#include "images.h"

// The modules written in C++: math, random, time, scone and fb.
// To add a module: write its functions, then add it to `modules` at the bottom.

namespace py {

namespace {

bool numbers(Args &a) {
    for (int64_t i = 0; i < a.n; i++)
        if (!a[i].is_num()) { fail("TypeError", "expected a number, not %s", type_name(a[i])); return false; }
    return true;
}
bool ints(Args &a, int64_t from = 0) {
    for (int64_t i = from; i < a.n; i++)
        if (!a[i].is_int()) { fail("TypeError", "expected an int, not %s", type_name(a[i])); return false; }
    return true;
}

// ---- math ----

Val domain() { return fail("ValueError", "math domain error"); }
Val m_sqrt(Args &a) { return !numbers(a) ? Val() : a[0].num() < 0 ? domain() : Val::real(d_sqrt(a[0].num())); }
Val m_sin(Args &a) { return numbers(a) ? Val::real(d_sin(a[0].num())) : Val(); }
Val m_cos(Args &a) { return numbers(a) ? Val::real(d_cos(a[0].num())) : Val(); }
Val m_tan(Args &a) { return numbers(a) ? Val::real(d_sin(a[0].num()) / d_cos(a[0].num())) : Val(); }
Val m_atan(Args &a) { return numbers(a) ? Val::real(d_atan2(a[0].num(), 1)) : Val(); }
Val m_atan2(Args &a) { return numbers(a) ? Val::real(d_atan2(a[0].num(), a[1].num())) : Val(); }
Val m_exp(Args &a) { return numbers(a) ? Val::real(d_exp(a[0].num())) : Val(); }
Val m_log(Args &a) {
    if (!numbers(a)) return Val();
    if (a[0].num() <= 0 || (a.n > 1 && a[1].num() <= 0)) return domain();
    double r = d_log(a[0].num());
    return Val::real(a.n > 1 ? r / d_log(a[1].num()) : r);
}
Val m_pow(Args &a) { return numbers(a) ? Val::real(d_pow(a[0].num(), a[1].num())) : Val(); }
Val m_hypot(Args &a) { return numbers(a) ? Val::real(d_sqrt(a[0].num() * a[0].num() + a[1].num() * a[1].num())) : Val(); }
Val to_whole(double d) {
    if (!(d > -9e18 && d < 9e18)) return fail("OverflowError", "cannot convert that float to an integer");
    return Val::integer(static_cast<int64_t>(d));
}
Val m_floor(Args &a) { return !numbers(a) ? Val() : a[0].is_int() ? Val::integer(a[0].i) : to_whole(d_floor(a[0].f)); }
Val m_ceil(Args &a) { return !numbers(a) ? Val() : a[0].is_int() ? Val::integer(a[0].i) : to_whole(-d_floor(-a[0].f)); }
Val m_fabs(Args &a) { return numbers(a) ? Val::real(a[0].num() < 0 ? -a[0].num() : a[0].num()) : Val(); }
Val m_radians(Args &a) { return numbers(a) ? Val::real(a[0].num() * (3.141592653589793 / 180)) : Val(); }
Val m_degrees(Args &a) { return numbers(a) ? Val::real(a[0].num() * (180 / 3.141592653589793)) : Val(); }
Val m_gcd(Args &a) {
    if (!ints(a)) return Val();
    uint64_t x = a[0].i < 0 ? 0 - static_cast<uint64_t>(a[0].i) : static_cast<uint64_t>(a[0].i);
    uint64_t y = a[1].i < 0 ? 0 - static_cast<uint64_t>(a[1].i) : static_cast<uint64_t>(a[1].i);
    while (y) { uint64_t t = x % y; x = y; y = t; }
    return Val::integer(static_cast<int64_t>(x));
}
const NativeDef math_functions[] = {
    {"sqrt", m_sqrt, 1, 1}, {"sin", m_sin, 1, 1}, {"cos", m_cos, 1, 1}, {"tan", m_tan, 1, 1}, {"atan", m_atan, 1, 1},
    {"atan2", m_atan2, 2, 2}, {"exp", m_exp, 1, 1}, {"log", m_log, 1, 2}, {"pow", m_pow, 2, 2},
    {"hypot", m_hypot, 2, 2}, {"floor", m_floor, 1, 1}, {"ceil", m_ceil, 1, 1}, {"fabs", m_fabs, 1, 1},
    {"radians", m_radians, 1, 1}, {"degrees", m_degrees, 1, 1}, {"gcd", m_gcd, 2, 2}, {nullptr, nullptr, 0, 0},
};

// ---- random (not for secrets) ----

uint64_t next_random() {
    uint64_t z = S->random += 0x9E3779B97F4A7C15ull;        // splitmix64
    z = (z ^ z >> 30) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ z >> 27) * 0x94D049BB133111EBull;
    return z ^ z >> 31;
}
double unit() { return static_cast<double>(next_random() >> 11) / 9007199254740992.0; }
// 0 <= result < n; n == 0 means the full 64 bits
uint64_t below(uint64_t n) { return n ? next_random() % n : next_random(); }
Val r_random(Args &) { return Val::real(unit()); }
Val r_seed(Args &a) { uint64_t h = __builtin_ia32_rdtsc(); if (a.n && !hash_of(a[0], &h)) return Val(); S->random = h; return Val::none(); }
Val r_randint(Args &a) {
    if (!ints(a)) return Val();
    if (a[0].i > a[1].i) return fail("ValueError", "empty range for randint()");
    uint64_t span = static_cast<uint64_t>(a[1].i) - static_cast<uint64_t>(a[0].i) + 1;
    return Val::integer(static_cast<int64_t>(static_cast<uint64_t>(a[0].i) + below(span)));
}
Val r_randrange(Args &a) {
    if (!ints(a)) return Val();
    int64_t low = a.n > 1 ? a[0].i : 0, high = a.n > 1 ? a[1].i : a[0].i;
    if (low >= high) return fail("ValueError", "empty range for randrange()");
    return Val::integer(static_cast<int64_t>(static_cast<uint64_t>(low) + below(static_cast<uint64_t>(high) - static_cast<uint64_t>(low))));
}
Val r_uniform(Args &a) { return numbers(a) ? Val::real(a[0].num() + (a[1].num() - a[0].num()) * unit()) : Val(); }
Val r_choice(Args &a) {
    Val n = length(a[0]);
    if (!n) return n;
    if (n.i <= 0) return fail("IndexError", "cannot choose from an empty sequence");
    return get_item(a[0], Val::integer(static_cast<int64_t>(below(static_cast<uint64_t>(n.i)))));
}
Val r_shuffle(Args &a) {
    if (a[0].t != LIST) return fail("TypeError", "shuffle() needs a list");
    Vec<Val> &v = a[0].list()->v;
    for (int64_t i = v.n - 1; i > 0; i--) {
        auto j = static_cast<int64_t>(below(static_cast<uint64_t>(i) + 1));
        Val t = v[i]; v[i] = v[j]; v[j] = t;
    }
    return Val::none();
}
const NativeDef random_functions[] = {
    {"random", r_random, 0, 0}, {"seed", r_seed, 0, 1}, {"randint", r_randint, 2, 2}, {"randrange", r_randrange, 1, 2},
    {"uniform", r_uniform, 2, 2}, {"choice", r_choice, 1, 1}, {"shuffle", r_shuffle, 1, 1}, {nullptr, nullptr, 0, 0},
};

// ---- time. There's no clock driver yet, so time() counts from boot. ----

Val t_time(Args &) { return Val::real(static_cast<double>(uptime_ms()) / 1000); }
Val t_sleep(Args &a) {
    if (!numbers(a)) return Val();
    double ms = a[0].num() * 1000;
    if (!(ms >= 0)) return fail("ValueError", "sleep length must be non-negative");
    sleep_ms(ms > 1e15 ? 1000000000000000ull : static_cast<uint64_t>(ms));
    return Val::none();
}
const NativeDef time_functions[] = {
    {"time", t_time, 0, 0}, {"monotonic", t_time, 0, 0}, {"perf_counter", t_time, 0, 0}, {"sleep", t_sleep, 1, 1},
    {nullptr, nullptr, 0, 0},
};

// ---- scone: talk to the rest of the system ----

Val o_run(Args &a) {
    if (a[0].t != STR) return fail("TypeError", "run() needs a string");
    run(a[0].str()->s);
    return Val::none();
}
Val o_launch(Args &a) {         // the same, but doesn't wait
    if (a[0].t != STR) return fail("TypeError", "launch() needs a string");
    return Val::boolean(launch(a[0].str()->s));
}
// list_apps() -> [{"id": "paint", "name": "Draw", ...}, ...]
Val o_apps(Args &) {
    auto *list = make<List>(LIST);
    Val out = list;
    for (const AppInfo &a : installed_apps) {
        Val d = make<Dict>(DICT);
        set_attr_in(d, "id", new_str(a.id));
        set_attr_in(d, "name", new_str(a.name));
        set_attr_in(d, "description", new_str(a.description));
        set_attr_in(d, "color", Val::integer(a.color));
        set_attr_in(d, "launcher", Val::boolean(a.launcher));
        set_attr_in(d, "private", Val::boolean(a.hidden));
        list->v.push(d);
    }
    return out;
}
// list_help() -> [{"app": "paint", "app_name": "Draw", "title": "Drawing", "text": "..."}, ...]
Val o_help(Args &) {
    auto *list = make<List>(LIST);
    Val out = list;
    for (const HelpPage &p : help_pages) {
        Val d = make<Dict>(DICT);
        set_attr_in(d, "app", new_str(p.app->id));
        set_attr_in(d, "app_name", new_str(p.app->name));
        set_attr_in(d, "title", new_str(p.title));
        set_attr_in(d, "text", new_str(p.text));
        list->v.push(d);
    }
    return out;
}
// app_file("levels/one.txt") -> what's in that file of the app's folder
Val o_app_file(Args &a) {
    if (a[0].t != STR) return fail("TypeError", "app_file() needs a name");
    Text path;
    path.add(S->folder);
    path.add(a[0]);
    path.add('\0');
    const Embedded *e = find_embedded(path.b.d);
    return e ? new_str(e->start, e->end - e->start) : fail("OSError", "there's no %s in the app's folder", a[0].str()->s);
}
Val o_started_by(Args &a) {
    if (a[0].t != STR) return fail("TypeError", "started_by() needs a name");
    return Val::boolean(started_by(a[0].str()->s));
}
Val o_terminal(Args &) { return Val::boolean(open_terminal()); }
Val o_clear(Args &) { console_clear(); return Val::none(); }
Val o_mem(Args &) {
    auto *t = make<List>(TUPLE);
    Val out = t;
    t->v.push(Val::integer(static_cast<int64_t>(heap_used())));
    t->v.push(Val::integer(static_cast<int64_t>(heap_total())));
    return out;
}
// ---- fb: the framebuffer ----
// Everything draws to a hidden buffer. fb.flush() puts it on the screen.

bool ready() {
    if (gfx_begin()) return true;
    fail("OSError", "no usable framebuffer");
    return false;
}
// Coordinates can be floats, and are kept in a range that can't overflow.
int coord(const Val &v) {
    double d = d_floor(v.num());
    return d > 100000 ? 100000 : d < -100000 ? -100000 : d == d ? static_cast<int>(d) : 0;
}
uint32_t colour(const Val &v) { return v.is_int() ? static_cast<uint32_t>(v.i & 0xFFFFFF) : 0; }
#define FB_ARGS() if (!numbers(a) || !ready()) return Val()

// ---- windows. Without one, the first thing drawn takes the whole screen. ----

int wanted_size(const Val &v) { int n = coord(v); return n < 1 ? 1 : n > 8192 ? 8192 : n; }
// (title, width, height, colour of the title bar, x, y). The last three can be left out.
bool window_args(Args &a, WindowStyle *style) {
    bool good = a[0].t == STR;
    for (int64_t i = 1; i < a.n; i++) if (!a[i].is_num()) good = false;
    if (!good) { fail("TypeError", "expected (title, width, height, colour, x, y)"); return false; }
    if (a.n > 3) style->title = colour(a[3]);
    if (a.n > 5) { style->x = coord(a[4]); style->y = coord(a[5]); }
    return true;
}
// Opens one, and returns its number.
Val g_window(Args &a) {
    WindowStyle style;
    if (!window_args(a, &style)) return Val();
    int id = gfx_open(a[0].str()->s, wanted_size(a[1]), wanted_size(a[2]), style);
    return id ? Val::integer(id) : fail("OSError", "couldn't open a window");
}
// Changes the one we're drawing in.
Val g_change(Args &a) {
    WindowStyle style;
    if (!window_args(a, &style)) return Val();
    return Val::boolean(gfx_change(a[0].str()->s, wanted_size(a[1]), wanted_size(a[2]), style));
}
Val g_select(Args &a) { if (!ints(a)) return Val(); gfx_select(a[0].i > 0 && a[0].i < 1000 ? static_cast<int>(a[0].i) : 0); return Val::none(); }
int last_window;                // which one fb.event()'s last result was for
Val g_event_window(Args &) { return Val::integer(last_window); }
Val g_screen_width(Args &) { return Val::integer(screen_width()); }
Val g_screen_height(Args &) { return Val::integer(screen_height()); }

Val g_width(Args &) { return Val::integer(gfx_width()); }
Val g_height(Args &) { return Val::integer(gfx_height()); }
Val g_clear(Args &a) {
    FB_ARGS();
    gfx_rect(0, 0, gfx_width(), gfx_height(), 0, a.n ? colour(a[0]) : 0);
    return Val::none();
}
Val g_pixel(Args &a) { FB_ARGS(); gfx_rect(coord(a[0]), coord(a[1]), 1, 1, 0, colour(a[2])); return Val::none(); }
Val g_get(Args &a) { FB_ARGS(); return Val::integer(gfx_get(coord(a[0]), coord(a[1]))); }
Val g_rect(Args &a) {
    FB_ARGS();
    gfx_rect(coord(a[0]), coord(a[1]), coord(a[2]), coord(a[3]), a.n > 5 ? coord(a[5]) : 0, colour(a[4]));
    return Val::none();
}
// The same order as in scone.h, with the radius before the colour.
Val c_gfx_rect(Args &a) {
    FB_ARGS();
    gfx_rect(coord(a[0]), coord(a[1]), coord(a[2]), coord(a[3]), coord(a[4]), colour(a[5]));
    return Val::none();
}
Val g_frame(Args &a) {
    FB_ARGS();
    int x = coord(a[0]), y = coord(a[1]), w = coord(a[2]), h = coord(a[3]);
    uint32_t c = colour(a[4]);
    if (w <= 0 || h <= 0) return Val::none();
    gfx_rect(x, y, w, 1, 0, c);
    gfx_rect(x, y + h - 1, w, 1, 0, c);
    gfx_rect(x, y, 1, h, 0, c);
    gfx_rect(x + w - 1, y, 1, h, 0, c);
    return Val::none();
}
Val g_line(Args &a) {
    FB_ARGS();
    gfx_line(coord(a[0]), coord(a[1]), coord(a[2]), coord(a[3]), colour(a[4]));
    return Val::none();
}
Val g_ellipse(Args &a) {
    FB_ARGS();
    int w = coord(a[2]), h = coord(a[3]);
    if (w > 10000 || h > 10000) return fail("ValueError", "ellipse is too big");
    gfx_ellipse(coord(a[0]), coord(a[1]), w, h, colour(a[4]), a.n < 6 || truthy(a[5]) == 1);
    return Val::none();
}
Val g_circle(Args &a) {     // x and y are the centre
    FB_ARGS();
    int r = coord(a[2]);
    if (r > 5000) return fail("ValueError", "circle is too big");
    gfx_ellipse(coord(a[0]) - r, coord(a[1]) - r, 2 * r + 1, 2 * r + 1, colour(a[3]), a.n < 5 || truthy(a[4]) == 1);
    return Val::none();
}
Val g_text(Args &a) {       // a line is 16 pixels tall, times scale
    if (!a[0].is_num() || !a[1].is_num() || !a[3].is_int() || (a.n > 4 && !a[4].is_int()))
        return fail("TypeError", "use text(x, y, text, colour, scale=1)");
    if (!ready()) return Val();
    Val s = to_str(a[2]);
    if (!s) return s;
    int64_t scale = a.n > 4 ? a[4].i : 1;
    gfx_text(coord(a[0]), coord(a[1]), s.str()->s, static_cast<size_t>(s.str()->n), colour(a[3]),
             scale < 1 ? 1 : scale > 64 ? 64 : static_cast<int>(scale));
    return Val::none();
}
Val g_text_width(Args &a) { // text_width(text, scale=1)
    if (a.n > 1 && !a[1].is_int()) return fail("TypeError", "use text_width(text, scale=1)");
    Val s = to_str(a[0]);
    if (!s) return s;
    int64_t scale = a.n > 1 ? a[1].i : 1;
    return Val::integer(gfx_text_width(s.str()->s, static_cast<size_t>(s.str()->n), scale < 1 ? 1 : scale > 64 ? 64 : static_cast<int>(scale)));
}
Val g_font(Args &a) {       // (font, size=0). In the order of Font in scone.h
    if (!a[0].is_int() || a[0].i < 0 || a[0].i > FONT_DISPLAY) return fail("ValueError", "font() takes FONT_SANS, FONT_BOLD, FONT_MONO or FONT_DISPLAY");
    if (a.n > 1 && (!a[1].is_int() || a[1].i < 0 || a[1].i > 500)) return fail("ValueError", "font() takes a size from 1 to 500, or 0 for the usual one");
    gfx_font(static_cast<Font>(a[0].i), a.n > 1 ? static_cast<int>(a[1].i) : 0);
    return Val::none();
}
Val g_symbol(Args &a) {     // symbol(x, y, name, size, color)
    static constexpr const char *names[] = {"alert", "check", "close", "download", "file", "folder", "image", "info", "maximize", "minimize",
                                            "person", "search", "settings", "terminal", "window"};
    if (!a[0].is_num() || !a[1].is_num() || a[2].t != STR || !a[3].is_num() || !a[4].is_int()) return fail("TypeError", "use symbol(x, y, name, size, color)");
    if (!ready()) return Val();
    const char *name = a[2].str()->s;
    int symbol = !strcmp(name, "mark") ? SYMBOL_MARK : !strcmp(name, "scutoidOS") ? SYMBOL_SCUTOIDOS : !strcmp(name, "Scutoid") ? SYMBOL_SCUTOID : 0;
    for (int i = 0; i < 15; i++) if (!strcmp(name, names[i])) symbol = SYMBOL_ALERT + i;
    if (!symbol) return fail("ValueError", "there's no symbol called %s", name);
    gfx_symbol(coord(a[0]), coord(a[1]), static_cast<Symbol>(symbol), coord(a[3]), colour(a[4]));
    return Val::none();
}
Val c_text_width(Args &a) { // (text, length, scale=1)
    if (a[0].t != STR || !a[1].is_int() || (a.n > 2 && !a[2].is_int())) return fail("TypeError", "use gfx_text_width(text, length, scale=1)");
    int64_t n = a[1].i < 0 ? 0 : a[1].i > a[0].str()->n ? a[0].str()->n : a[1].i, scale = a.n > 2 ? a[2].i : 1;
    return Val::integer(gfx_text_width(a[0].str()->s, static_cast<size_t>(n), scale < 1 ? 1 : scale > 64 ? 64 : static_cast<int>(scale)));
}
// A picture from the app's folder ("cat.png") or the disk ("/cat.png").
Image *picture(const Val &name) {
    if (name.t != STR) { fail("TypeError", "expected the name of a picture, not %s", type_name(name)); return nullptr; }
    Text folder;
    folder.add(S->folder);
    folder.add('\0');
    const char *problem;
    Image *image = known_image(name.str()->s, &problem, folder.b.d);
    if (!image) fail("OSError", "%s: %s", name.str()->s, problem);
    return image;
}
Val g_image(Args &a) {      // image(x, y, name, width=-1, height=-1), where -1 is to match the other one
    bool good = true;
    for (int64_t i = 0; i < a.n; i++) if (i != 2 && !a[i].is_num()) good = false;
    if (!good) return fail("TypeError", "use image(x, y, name, width, height)");
    if (!ready()) return Val();
    Image *image = picture(a[2]);
    if (!image) return Val();
    gfx_image(coord(a[0]), coord(a[1]), image, a.n > 3 ? coord(a[3]) : -1, a.n > 4 ? coord(a[4]) : -1);
    return Val::none();
}
Val g_icon(Args &a) {       // icon(x, y, app, size) -> False if that app has none
    if (!a[0].is_num() || !a[1].is_num() || a[2].t != STR || !a[3].is_num()) return fail("TypeError", "use icon(x, y, app, size)");
    if (!ready()) return Val();
    return Val::boolean(gfx_icon(coord(a[0]), coord(a[1]), a[2].str()->s, coord(a[3])));
}
Val g_image_size(Args &a) { // image_size(name) -> (width, height)
    Image *image = picture(a[0]);
    if (!image) return Val();
    auto *t = make<List>(TUPLE);
    Val out = t;
    t->v.push(Val::integer(image->w));
    t->v.push(Val::integer(image->h));
    return out;
}
Val g_clip(Args &a) {       // clip(x, y, w, h) limits drawing; clip() removes the limit
    if (a.n && a.n != 4) return fail("TypeError", "clip() takes 0 or 4 arguments");
    FB_ARGS();
    if (a.n) gfx_clip(coord(a[0]), coord(a[1]), coord(a[2]), coord(a[3]));
    else gfx_clip(0, 0, gfx_width(), gfx_height());
    return Val::none();
}
Val g_flush(Args &) { if (!ready()) return Val(); gfx_flush(); return Val::none(); }
Val g_close(Args &) { gfx_end(); return Val::none(); }

Val g_cursor(Args &a) {
    if (!ready()) return Val();
    gfx_cursor(truthy(a[0]) == 1);
    return Val::none();
}
Val g_mouse(Args &) {
    int x, y;
    mouse_position(&x, &y);
    auto *t = make<List>(TUPLE);
    Val out = t;
    t->v.push(Val::integer(x));
    t->v.push(Val::integer(y));
    return out;
}

// event(timeout=0): waits up to that many seconds. Returns None,
// ("key", name), ("mouse", x, y, buttons), or ("close",) when the x is clicked.
Val g_event(Args &a) {
    if (!numbers(a)) return Val();
    double ms = a.n ? a[0].num() * 1000 : 0;
    Event e = next_event(ms > 0 ? ms > 1e12 ? 1000000000000ull : static_cast<uint64_t>(ms) : 0);
    if (e.type == Event::NONE || e.type == Event::WINDOWS) return Val::none();
    last_window = e.window;
    auto *t = make<List>(TUPLE);
    Val out = t;
    if (e.type == Event::CLOSE) { t->v.push(intern("close")); return out; }
    if (e.type == Event::MOUSE) {
        t->v.push(intern("mouse"));
        t->v.push(Val::integer(e.x));
        t->v.push(Val::integer(e.y));
        t->v.push(Val::integer(e.buttons));
        return out;
    }
    t->v.push(intern("key"));
    const char *name = nullptr;
    char tmp[8] = {static_cast<char>(e.key), 0};
    switch (e.key) {
    case '\n': name = "enter"; break;
    case '\b': name = "backspace"; break;
    case '\t': name = "tab"; break;
    case 27: name = "esc"; break;
    case KEY_UP: name = "up"; break;
    case KEY_DOWN: name = "down"; break;
    case KEY_LEFT: name = "left"; break;
    case KEY_RIGHT: name = "right"; break;
    case KEY_HOME: name = "home"; break;
    case KEY_END: name = "end"; break;
    case KEY_PAGEUP: name = "pageup"; break;
    case KEY_PAGEDOWN: name = "pagedown"; break;
    case KEY_DELETE: name = "delete"; break;
    default:
        if (e.key < 27) ksnprintf(tmp, sizeof tmp, "ctrl+%c", 'a' + e.key - 1);
        name = tmp;
    }
    t->v.push(intern(name));
    return out;
}

const NativeDef fb_functions[] = {
    {"width", g_width, 0, 0}, {"height", g_height, 0, 0}, {"clear", g_clear, 0, 1}, {"pixel", g_pixel, 3, 3},
    {"get", g_get, 2, 2}, {"rect", g_rect, 5, 6}, {"frame", g_frame, 5, 5}, {"line", g_line, 5, 5},
    {"ellipse", g_ellipse, 5, 6}, {"circle", g_circle, 4, 5}, {"text", g_text, 4, 5}, {"text_width", g_text_width, 1, 2}, {"font", g_font, 1, 2}, {"symbol", g_symbol, 5, 5},
    {"image", g_image, 3, 5}, {"image_size", g_image_size, 1, 1}, {"icon", g_icon, 4, 4}, {"clip", g_clip, 0, 4},
    {"flush", g_flush, 0, 0}, {"close", g_close, 0, 0}, {"cursor", g_cursor, 1, 1}, {"mouse", g_mouse, 0, 0},
    {"event", g_event, 0, 1}, {"window", g_window, 3, 6}, {"change", g_change, 3, 6}, {"select", g_select, 1, 1},
    {"event_window", g_event_window, 0, 0}, {"screen_width", g_screen_width, 0, 0}, {"screen_height", g_screen_height, 0, 0},
    {nullptr, nullptr, 0, 0},
};

// ---- the functions from user/lib/scone.h, under the same names ----

Val c_kprintf(Args &a) {
    if (a[0].t != STR) return fail("TypeError", "kprintf() needs a format string first");
    auto *t = make<List>(TUPLE);
    Val rest = t;
    for (int64_t i = 1; i < a.n; i++) t->v.push(a[i]);
    Val s = percent_format(a[0], rest);
    if (!s) return s;
    console_write(s.str()->s, static_cast<size_t>(s.str()->n));
    return Val::none();
}
Val c_readline(Args &a) {       // None on Ctrl+C or Ctrl+D
    if (a.n && a[0].t != STR) return fail("TypeError", "readline() needs a string");
    if (gfx_active()) return fail("RuntimeError", "readline() can't be used while graphics are showing");
    char line[512];
    long n = readline(a.n ? a[0].str()->s : "", line, sizeof line);
    return n < 0 ? Val::none() : new_str(line, n);
}
// Ordinary keys are chars, so they compare with 'g'. The rest are KEY_UP and so on.
Val key_value(int key) { return key < 128 ? new_char(static_cast<char>(key)) : Val::integer(key); }
Val c_read_key(Args &) { return key_value(read_key()); }
Val c_next_event(Args &a) {
    if (!ints(a)) return Val();
    Event e = next_event(a[0].i < 0 ? 0 : static_cast<uint64_t>(a[0].i));
    Val scone = import_module(intern("scone"));
    Val cls = scone ? get_attr(scone, intern("Event")) : Val();
    if (!cls) return cls;
    Val attrs = make<Dict>(DICT);
    set_attr_in(attrs, "type", Val::integer(e.type));
    set_attr_in(attrs, "key", e.type == Event::KEY ? key_value(e.key) : Val::integer(0));
    set_attr_in(attrs, "x", Val::integer(e.x));
    set_attr_in(attrs, "y", Val::integer(e.y));
    set_attr_in(attrs, "buttons", Val::integer(e.buttons));
    set_attr_in(attrs, "window", Val::integer(e.window));
    return make<Inst>(cls, attrs);
}
Val c_input_clear(Args &) { input_clear(); return Val::none(); }
Val c_uptime_ms(Args &) { return Val::integer(static_cast<int64_t>(uptime_ms())); }
Val c_sleep_ms(Args &a) {
    if (!ints(a)) return Val();
    if (a[0].i > 0) sleep_ms(static_cast<uint64_t>(a[0].i));
    return Val::none();
}
Val c_heap_total(Args &) { return Val::integer(static_cast<int64_t>(heap_total())); }
Val c_heap_used(Args &) { return Val::integer(static_cast<int64_t>(heap_used())); }
Val run_with(Args &a, bool wait) {      // run_program("hello", ["hello", "Bob"]) -> did it work?
    if (a[0].t != STR) return fail("TypeError", "run_program() needs a name");
    const char *argv[32] = {a[0].str()->s};
    int argc = 1;
    if (a.n > 1) {
        if (a[1].t != LIST && a[1].t != TUPLE) return fail("TypeError", "run_program()'s arguments must be a list");
        if (a[1].list()->v.n > 32) return fail("ValueError", "run_program() takes at most 32 arguments");
        argc = 0;
        for (Val &v : a[1].list()->v) {
            if (v.t != STR) return fail("TypeError", "run_program()'s arguments must be strings");
            argv[argc++] = v.str()->s;
        }
    }
    return Val::boolean(wait ? run_program(a[0].str()->s, argc, argv) : start_program(a[0].str()->s, argc, argv));
}
Val c_run_program(Args &a) { return run_with(a, true); }
Val c_start_program(Args &a) { return run_with(a, false); }
Val c_gfx_begin(Args &) { return Val::boolean(gfx_begin()); }
Val c_gfx_active(Args &) { return Val::boolean(gfx_active()); }
Val c_gfx_text(Args &a) {       // (x, y, text, length, colour, scale=1)
    if (!a[0].is_num() || !a[1].is_num() || a[2].t != STR || !a[3].is_int() || !a[4].is_int() || (a.n > 5 && !a[5].is_int()))
        return fail("TypeError", "use gfx_text(x, y, text, length, colour, scale=1)");
    if (!ready()) return Val();
    int64_t n = a[3].i < 0 ? 0 : a[3].i > a[2].str()->n ? a[2].str()->n : a[3].i, scale = a.n > 5 ? a[5].i : 1;
    gfx_text(coord(a[0]), coord(a[1]), a[2].str()->s, static_cast<size_t>(n), colour(a[4]),
             scale < 1 ? 1 : scale > 64 ? 64 : static_cast<int>(scale));
    return Val::none();
}

// ---- files. What goes wrong is raised as OSError. ----

Val file_failed(const Val &path, int64_t error) { return fail("OSError", "%s: %s", path.str()->s, error_text(error)); }
bool paths(Args &a, int64_t count) {
    for (int64_t i = 0; i < count; i++) {
        if (a[i].t != STR) { fail("TypeError", "expected a path, not %s", type_name(a[i])); return false; }
        if (static_cast<int64_t>(strlen(a[i].str()->s)) != a[i].str()->n) { fail("ValueError", "a path can't have '\\0' in it"); return false; }
    }
    return true;
}
Val f_load(Args &a) {           // load_file(path) -> everything in it
    if (!paths(a, 1)) return Val();
    size_t size;
    int64_t error;
    char *data = load_file(a[0].str()->s, &size, &error);
    if (!data) return file_failed(a[0], error);
    Val out = new_str(data, static_cast<int64_t>(size));
    kfree(data);
    return out;
}
Val store(Args &a, bool add) {
    if (!paths(a, 1)) return Val();
    if (a[1].t != STR) return fail("TypeError", "only text can go in a file, not %s: use str()", type_name(a[1]));
    const Str *s = a[1].str();
    int64_t r = add ? write_file(a[0].str()->s, s->s, static_cast<size_t>(s->n), FILE_END)
                    : save_file(a[0].str()->s, s->s, static_cast<size_t>(s->n));
    return r < 0 ? file_failed(a[0], r) : Val::none();
}
Val f_save(Args &a) { return store(a, false); }
Val f_append(Args &a) { return store(a, true); }
Val f_list(Args &a) {           // list_files(folder="/") -> names. Folders end with a /.
    if (!paths(a, a.n)) return Val();
    auto *list = make<List>(LIST);
    Val out = list;
    FileInfo f = {};
    while (next_file(a.n ? a[0].str()->s : "/", &f)) {
        Text name;
        name.add(f.name);
        if (f.folder) name.add('/');
        list->v.push(name.done());
    }
    if (f.error) return a.n ? file_failed(a[0], f.error) : fail("OSError", "%s", error_text(f.error));
    return out;
}
Val f_exists(Args &a) {
    if (!paths(a, 1)) return Val();
    FileInfo f;
    int64_t r = file_info(a[0].str()->s, &f);
    return r && r != E_NOT_FOUND ? file_failed(a[0], r) : Val::boolean(!r);
}
Val done(const Val &path, int64_t r) { return r < 0 ? file_failed(path, r) : Val::none(); }
Val f_delete(Args &a) { return paths(a, 1) ? done(a[0], delete_file(a[0].str()->s)) : Val(); }
Val f_folder(Args &a) { return paths(a, 1) ? done(a[0], make_folder(a[0].str()->s)) : Val(); }
Val f_move(Args &a) { return paths(a, 2) ? done(a[0], move_file(a[0].str()->s, a[1].str()->s)) : Val(); }

const NativeDef scone_functions[] = {
    {"load_file", f_load, 1, 1}, {"save_file", f_save, 2, 2}, {"append_file", f_append, 2, 2}, {"list_files", f_list, 0, 1},
    {"file_exists", f_exists, 1, 1}, {"delete_file", f_delete, 1, 1}, {"make_folder", f_folder, 1, 1}, {"move_file", f_move, 2, 2},
    {"run", o_run, 1, 1}, {"launch", o_launch, 1, 1}, {"open_terminal", o_terminal, 0, 0},
    {"list_apps", o_apps, 0, 0}, {"list_help", o_help, 0, 0}, {"app_file", o_app_file, 1, 1}, {"started_by", o_started_by, 1, 1}, {"start_program", c_start_program, 1, 2},
    {"clear", o_clear, 0, 0}, {"mem", o_mem, 0, 0},
    {"kprintf", c_kprintf, 1, -1}, {"console_clear", o_clear, 0, 0}, {"readline", c_readline, 0, 1},
    {"read_key", c_read_key, 0, 0}, {"next_event", c_next_event, 1, 1}, {"input_clear", c_input_clear, 0, 0},
    {"mouse_position", g_mouse, 0, 0}, {"uptime_ms", c_uptime_ms, 0, 0}, {"sleep_ms", c_sleep_ms, 1, 1},
    {"heap_total", c_heap_total, 0, 0}, {"heap_used", c_heap_used, 0, 0}, {"run_program", c_run_program, 1, 2},
    {"gfx_begin", c_gfx_begin, 0, 0}, {"gfx_open", g_window, 3, 6}, {"gfx_change", g_change, 3, 6}, {"gfx_select", g_select, 1, 1},
    {"screen_width", g_screen_width, 0, 0}, {"screen_height", g_screen_height, 0, 0},
    {"gfx_end", g_close, 0, 0}, {"gfx_active", c_gfx_active, 0, 0},
    {"gfx_width", g_width, 0, 0}, {"gfx_height", g_height, 0, 0}, {"gfx_clip", g_clip, 4, 4},
    {"gfx_rect", c_gfx_rect, 6, 6}, {"gfx_get", g_get, 2, 2}, {"gfx_line", g_line, 5, 5},
    {"gfx_ellipse", g_ellipse, 5, 6}, {"gfx_text", c_gfx_text, 5, 6}, {"gfx_text_width", c_text_width, 2, 3}, {"gfx_font", g_font, 1, 2}, {"gfx_symbol", g_symbol, 5, 5},
    {"gfx_image", g_image, 3, 5}, {"gfx_icon", g_icon, 4, 4}, {"image_size", g_image_size, 1, 1}, {"gfx_flush", g_flush, 0, 0},
    {"gfx_cursor", g_cursor, 1, 1}, {nullptr, nullptr, 0, 0},
};

void add_scone_constants(const Val &attrs) {
    const struct { const char *name; int key; } keys[] = {
        {"KEY_UP", KEY_UP}, {"KEY_DOWN", KEY_DOWN}, {"KEY_LEFT", KEY_LEFT}, {"KEY_RIGHT", KEY_RIGHT}, {"KEY_HOME", KEY_HOME},
        {"KEY_END", KEY_END}, {"KEY_PAGEUP", KEY_PAGEUP}, {"KEY_PAGEDOWN", KEY_PAGEDOWN}, {"KEY_DELETE", KEY_DELETE}};
    for (auto &k : keys) set_attr_in(attrs, k.name, Val::integer(k.key));
    auto *c = make<Class>();
    Val cls = c;
    c->name = intern("Event");
    c->base = Val::none();
    c->attrs = make<Dict>(DICT);
    set_attr_in(c->attrs, "NONE", Val::integer(Event::NONE));
    set_attr_in(c->attrs, "KEY", Val::integer(Event::KEY));
    set_attr_in(c->attrs, "MOUSE", Val::integer(Event::MOUSE));
    set_attr_in(c->attrs, "CLOSE", Val::integer(Event::CLOSE));
    set_attr_in(c->attrs, "WINDOWS", Val::integer(Event::WINDOWS));
    set_attr_in(attrs, "Event", cls);
}

const struct { const char *name; const NativeDef *functions; } modules[] = {
    {"math", math_functions}, {"random", random_functions}, {"time", time_functions},
    {"scone", scone_functions}, {"fb", fb_functions},
};

}

Val import_native(const char *name) {
    for (auto &m : modules) {
        if (strcmp(m.name, name)) continue;
        auto *mod = make<Module>();
        Val out = mod;
        mod->name = new_str(name);
        mod->attrs = make<Dict>(DICT);
        for (const NativeDef *d = m.functions; d->name; d++) set_attr_in(mod->attrs, d->name, Val(make<Native>(d)));
        if (m.functions == math_functions) {
            set_attr_in(mod->attrs, "pi", Val::real(3.141592653589793));
            set_attr_in(mod->attrs, "e", Val::real(2.718281828459045));
            set_attr_in(mod->attrs, "inf", Val::real(__builtin_inf()));
            set_attr_in(mod->attrs, "nan", Val::real(__builtin_nan("")));
        }
        if (m.functions == scone_functions || m.functions == fb_functions) {
            set_attr_in(mod->attrs, "FONT_SANS", Val::integer(FONT_SANS));
            set_attr_in(mod->attrs, "FONT_BOLD", Val::integer(FONT_BOLD));
            set_attr_in(mod->attrs, "FONT_MONO", Val::integer(FONT_MONO));
            set_attr_in(mod->attrs, "FONT_DISPLAY", Val::integer(FONT_DISPLAY));
        }
        if (m.functions == scone_functions) {
            set_attr_in(mod->attrs, "argv", S->argv);
            add_scone_constants(mod->attrs);
        }
        return out;
    }
    return Val();
}

}
