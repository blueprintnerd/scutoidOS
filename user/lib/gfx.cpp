#include "fonts.h"
#include "images.h"
#include "scone.h"
#include "sys.h"

// Each program draws in memory of its own. gfx_flush() copies what changed to memory
// shared with the console server, so that never holds a half-finished picture.

namespace {

struct Picture {
    int server_id;              // 0: unused
    int w, h;
    uint32_t *pixels;           // what we draw in
    uint32_t *shared;           // what the console sees
    WindowSpec spec;
};
constexpr int MAX_PICTURES = 16;
Picture pictures[MAX_PICTURES];
Picture *now;                   // the one we're drawing in

Service console = {"console"};
uint32_t *back;                 // its pixels
int width, height;
int clip_x0, clip_y0, clip_x1, clip_y1;
int new_x0, new_y0, new_x1, new_y1;     // what's been drawn in since the last flush

int imax(int a, int b) { return a > b ? a : b; }
int imin(int a, int b) { return a < b ? a : b; }

FontState font = {FONT_SANS, 0};
constexpr int LETTERS = 15;             // the usual size
int line_height(int scale) { return (font.size ? font.size * 5 / 4 : 16) * scale; }

void touched(int x0, int y0, int x1, int y1) {
    if (x0 >= x1 || y0 >= y1) return;
    new_x0 = imin(new_x0, x0); new_y0 = imin(new_y0, y0);
    new_x1 = imax(new_x1, x1); new_y1 = imax(new_y1, y1);
}
// n pixels in a row, two at a time.
void fill(uint32_t *to, int n, uint32_t color) {
    if (n & 1) to[--n] = color;
    uint64_t pair = uint64_t{color} << 32 | color, pairs = static_cast<uint64_t>(n) / 2;
    __asm__ volatile ("rep stosq" : "+D"(to), "+c"(pairs) : "a"(pair) : "memory");
}
void nothing_new() { new_x0 = new_y0 = 1 << 30; new_x1 = new_y1 = 0; }

// How much of a pixel is inside a circle, 0 to 255. dx and dy: from its centre to the circle's.
uint32_t in_circle(double dx, double dy, double radius) {
    double in = radius - square_root(dx * dx + dy * dy) + 0.5;
    return in <= 0 ? 0 : in >= 1 ? 255 : static_cast<uint32_t>(in * 255);
}

// The slope in the brand kit: a wide curve, 45 degrees, and a tight curve. It's 49 wide for a height of 40.
// How far right it reaches at a height, from 0 at the top to 1.
double slope(double down) {
    double y = down * 40;
    if (y < 3.51) return (0.03 + square_root(144 - (12 - y) * (12 - y))) / 40;
    if (y < 37.66) return (5 + y) / 40;
    return (48.31 - square_root(64 - (y - 32) * (y - 32))) / 40;
}

void dot(int x, int y, uint32_t c) {
    if (x >= clip_x0 && x < clip_x1 && y >= clip_y0 && y < clip_y1) back[y * width + x] = c;
}

void draw_in(uint32_t *pixels, int w, int h) {
    back = pixels;
    width = pixels ? w : 0;
    height = pixels ? h : 0;
    gfx_clip(0, 0, width, height);
    new_x0 = new_y0 = 0;            // all of it, as we don't know what was flushed
    new_x1 = width; new_y1 = height;
}

void select(Picture *p) {
    now = p;
    if (p) draw_in(p->pixels, p->w, p->h);
    else draw_in(nullptr, 0, 0);
}

bool map(Picture *p, int64_t id) {
    int64_t address = syscall(SYS_SHM_MAP, static_cast<uint64_t>(id));
    p->shared = address < 0 ? nullptr : reinterpret_cast<uint32_t *>(address);
    return p->shared;
}

int64_t send_spec(int type, int id, const WindowSpec &spec, int64_t *memory) {
    Message m;
    m.type = type;
    m.a[0] = id;
    m.size = sizeof spec;
    memcpy(m.data, &spec, sizeof spec);
    console.call(&m);
    *memory = m.a[1];
    return m.a[0];
}

void send_close(int id) {
    Message m;
    m.type = MSG_WINDOW_CLOSE;
    m.a[0] = id;
    m.size = 0;
    console.call(&m);
}

// Make the console's side of a window. `id` is the number it had before, if any.
bool connect(Picture *p, int id) {
    int64_t memory, r = send_spec(MSG_WINDOW_OPEN, id, p->spec, &memory);
    if (r <= 0) return false;
    if (!map(p, memory)) { send_close(static_cast<int>(r)); return false; }
    p->server_id = static_cast<int>(r);
    return true;
}

void drop(Picture *p) {
    if (p->shared) syscall(SYS_SHM_UNMAP, as_arg(p->shared));
    kfree(p->pixels);
    *p = {};
}

WindowSpec make_spec(const char *title, int w, int h, const WindowStyle &s) {
    WindowSpec spec = {};
    bool whole = s.fullscreen || s.desktop;
    spec.x = s.x;
    spec.y = s.y;
    spec.w = whole ? screen_width() : w;
    spec.h = whole ? screen_height() : h;
    spec.flags = (s.fullscreen ? uint32_t{WINDOW_FULLSCREEN} : 0) | (s.desktop ? uint32_t{WINDOW_DESKTOP} : 0)
               | (s.cursor ? uint32_t{WINDOW_CURSOR} : 0) | (s.game_keys ? uint32_t{WINDOW_GAME_KEYS} : 0);
    spec.title_color = s.title;
    spec.title_text = s.title_text;
    spec.shadow = s.shadow;
    spec.title_height = s.title_height;
    spec.radius = s.radius;
    spec.dock = s.dock;
    ksnprintf(spec.title, sizeof spec.title, "%s", title);
    return spec;
}

uint32_t *new_pixels(int w, int h) {
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return nullptr;
    size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
    auto *p = static_cast<uint32_t *>(kmalloc(bytes));
    if (p) memset(p, 0, bytes);
    return p;
}

bool send_flush(Picture *p, int x0, int y0, int x1, int y1) {
    for (int y = y0; y < y1; y++)
        memcpy(p->shared + y * p->w + x0, p->pixels + y * p->w + x0, static_cast<size_t>(x1 - x0) * 4);
    Message m;
    m.type = MSG_WINDOW_FLUSH;
    m.size = 0;
    m.a[0] = p->server_id;
    m.a[1] = x0; m.a[2] = y0; m.a[3] = x1 - x0; m.a[4] = y1 - y0;
    console.call(&m);
    return m.a[0] == 0;
}

// The console was restarted, and has forgotten this window.
bool reconnect(Picture *p) {
    if (p->shared) syscall(SYS_SHM_UNMAP, as_arg(p->shared));
    p->shared = nullptr;
    send_close(p->server_id);           // if it does still know it
    return connect(p, p->server_id) && send_flush(p, 0, 0, p->w, p->h);
}

void screen_size(int *w, int *h) {
    static int sw, sh;
    if (!sw) {
        SystemInfo i = sys_info();
        if (i.fb_address) { sw = static_cast<int>(i.fb_width); sh = static_cast<int>(i.fb_height); }
    }
    *w = sw;
    *h = sh;
}

}

int screen_width() { int w, h; screen_size(&w, &h); return w; }
int screen_height() { int w, h; screen_size(&w, &h); return h; }
int gfx_width() { return back ? width : screen_width(); }
int gfx_height() { return back ? height : screen_height(); }
bool gfx_active() { return now; }

int gfx_open(const char *title, int w, int h, const WindowStyle &style) {
    for (int i = 0; i < MAX_PICTURES; i++) {
        Picture *p = &pictures[i];
        if (p->pixels) continue;
        p->spec = make_spec(title, w, h, style);
        p->w = p->spec.w;
        p->h = p->spec.h;
        p->pixels = new_pixels(p->w, p->h);
        if (!p->pixels || !connect(p, 0)) { drop(p); return 0; }
        select(p);
        return i + 1;
    }
    return 0;
}

bool gfx_change(const char *title, int w, int h, const WindowStyle &style) {
    if (!now) return false;
    WindowSpec spec = make_spec(title, w, h, style);
    spec.flags = (spec.flags & ~uint32_t{WINDOW_DESKTOP}) | (now->spec.flags & WINDOW_DESKTOP);
    if (!memcmp(&spec, &now->spec, sizeof spec)) return true;
    uint32_t *pixels = nullptr;
    if (spec.w != now->w || spec.h != now->h) {
        if (!(pixels = new_pixels(spec.w, spec.h))) return false;
        for (int y = 0; y < imin(spec.h, now->h); y++)
            memcpy(pixels + y * spec.w, now->pixels + y * now->w, static_cast<size_t>(imin(spec.w, now->w)) * 4);
    }
    int64_t memory, r = send_spec(MSG_WINDOW_CHANGE, now->server_id, spec, &memory);
    if (r == E_DENIED) {                    // it was restarted: the new window will be the right size
        r = 0;
        memory = 0;
        if (pixels && now->shared) { syscall(SYS_SHM_UNMAP, as_arg(now->shared)); now->shared = nullptr; }
    }
    if (r < 0) { kfree(pixels); return false; }
    now->spec = spec;
    if (!pixels) return true;
    kfree(now->pixels);
    now->pixels = pixels;
    now->w = spec.w;
    now->h = spec.h;
    if (memory) {
        syscall(SYS_SHM_UNMAP, as_arg(now->shared));
        map(now, memory);
    }
    select(now);
    return true;
}

void gfx_select(int window) {
    if (window < 1 || window > MAX_PICTURES || !pictures[window - 1].pixels) return;
    if (now != &pictures[window - 1]) select(&pictures[window - 1]);
}

bool gfx_begin() {
    if (now) return true;
    WindowStyle style;
    style.fullscreen = true;
    style.cursor = false;
    return gfx_open("Fullscreen", 0, 0, style);
}

void gfx_end() {
    if (!now) return;
    send_close(now->server_id);
    drop(now);
    Picture *other = nullptr;
    for (Picture &p : pictures) if (p.pixels) other = &p;
    select(other);
}

void gfx_flush() {
    if (!now) return;
    int x0 = new_x0, y0 = new_y0, x1 = new_x1, y1 = new_y1;
    nothing_new();
    if (now->shared && (x0 >= x1 || y0 >= y1 || send_flush(now, x0, y0, x1, y1))) return;
    reconnect(now);
}

void gfx_restore() {
    for (Picture &p : pictures) if (p.pixels) reconnect(&p);
}

int gfx_window(int server_id) {
    for (int i = 0; i < MAX_PICTURES; i++) if (pictures[i].pixels && pictures[i].server_id == server_id) return i + 1;
    return 0;
}
int gfx_server_window() { return now ? now->server_id : 0; }

void gfx_target(uint32_t *pixels, int w, int h) {
    if (pixels) draw_in(pixels, w, h);
    else select(now);
}

void gfx_cursor(bool visible) {
    if (!now || visible == !!(now->spec.flags & WINDOW_CURSOR)) return;
    now->spec.flags ^= WINDOW_CURSOR;
    int64_t memory;
    send_spec(MSG_WINDOW_CHANGE, now->server_id, now->spec, &memory);
}

void gfx_clip(int x, int y, int w, int h) {
    clip_x0 = imax(x, 0);
    clip_y0 = imax(y, 0);
    clip_x1 = imin(x + w, width);
    clip_y1 = imin(y + h, height);
}

void gfx_rect(int rect_x, int rect_y, int rect_w, int rect_h, int radius, uint32_t color) {
    if (rect_w <= 0 || rect_h <= 0) return;
    int max_radius = (rect_w < rect_h ? rect_w : rect_h) / 2;
    if (radius < 0) radius = 0;
    if (radius > max_radius) radius = max_radius;
    int start_x = imax(rect_x, clip_x0);
    int end_x   = imin(rect_x + rect_w, clip_x1);
    int start_y = imax(rect_y, clip_y0);
    int end_y   = imin(rect_y + rect_h, clip_y1);
    touched(start_x, start_y, end_x, end_y);
    int inner_left   = rect_x + radius;
    int inner_right  = rect_x + rect_w - radius - 1;
    int inner_top    = rect_y + radius;
    int inner_bottom = rect_y + rect_h - radius - 1;

    for (int py = start_y; py < end_y; py++) {
        uint32_t *row = back + py * width;
        if (py >= inner_top && py <= inner_bottom) {        // no corners in this row
            if (start_x < end_x) fill(row + start_x, end_x - start_x, color);
            continue;
        }
        for (int px = start_x; px < end_x; px++) {
            if (px >= inner_left && px <= inner_right) { row[px] = color; continue; }
            double dx = px < inner_left ? inner_left - px - 0.5 : px - inner_right - 0.5;
            double dy = py < inner_top ? inner_top - py - 0.5 : py - inner_bottom - 0.5;
            uint32_t alpha = in_circle(dx, dy, radius);
            if (alpha) row[px] = mix(row[px], color, alpha);
        }
    }
}

int gfx_step_width(int h) { return h * 49 / 40; }
int gfx_step_edge(int row, int h) { return h > 0 && row >= 0 && row < h ? static_cast<int>(slope((row + 0.5) / h) * h + 0.5) : 0; }

void gfx_step(int x, int y, int w, int h, int radius, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    int x0 = imax(x, clip_x0), x1 = imin(x + w + gfx_step_width(h) + 1, clip_x1), y0 = imax(y, clip_y0), y1 = imin(y + h, clip_y1);
    touched(x0, y0, x1, y1);
    constexpr int PARTS = 4;                // each row is this many thin ones, for a smooth edge
    for (int py = y0; py < y1; py++) {
        double ends[PARTS];
        for (int i = 0; i < PARTS; i++) ends[i] = x + w + slope((py - y + (i + 0.5) / PARTS) / h) * h;
        for (int px = x0; px < x1; px++) {
            double part = 0;
            for (double end : ends) part += end >= px + 1 ? 1 : end <= px ? 0 : end - px;
            uint32_t alpha = static_cast<uint32_t>(part * 255 / PARTS);
            if (px < x + radius && py < y + radius) alpha = in_circle(x + radius - px - 0.5, y + radius - py - 0.5, radius);
            uint32_t &to = back[py * width + px];
            if (alpha) to = alpha == 255 ? color : mix(to, color, alpha);
        }
    }
}

void gfx_see_through(int x, int y, int w, int h) {
    int x0 = imax(x, clip_x0), x1 = imin(x + w, clip_x1), y0 = imax(y, clip_y0), y1 = imin(y + h, clip_y1);
    touched(x0, y0, x1, y1);
    for (int py = y0; py < y1; py++) for (int px = x0; px < x1; px++) back[py * width + px] |= SEE_THROUGH;
}

void gfx_image(int x, int y, int w, int h, const uint32_t *image, int image_w, int image_h) {
    if (w <= 0 || h <= 0 || image_w <= 0 || image_h <= 0) return;
    int x0 = imax(x, clip_x0), x1 = imin(x + w, clip_x1), y0 = imax(y, clip_y0), y1 = imin(y + h, clip_y1);
    if (x0 >= x1 || y0 >= y1) return;
    touched(x0, y0, x1, y1);
    auto row_size = static_cast<size_t>(x1 - x0) * 4;
    int last = -1;
    for (int py = y0; py < y1; py++) {
        int from = static_cast<int>(int64_t{py - y} * image_h / h);
        uint32_t *to = back + py * width;
        if (from == last) { memcpy(to + x0, to - width + x0, row_size); continue; }     // the same as the row above
        last = from;
        const uint32_t *row = image + from * image_w;
        // How far along the image each pixel is, in 65536ths.
        auto step = static_cast<uint64_t>((int64_t{image_w} << 16) / w), at = step * static_cast<uint64_t>(x0 - x) + step / 2;
        for (int px = x0; px < x1; px++, at += step) to[px] = row[at >> 16];
    }
}

void gfx_image(int x, int y, Image *image, int w, int h) {
    if (!image || !image->pixels || image->w <= 0 || image->h <= 0) return;
    auto in_proportion = [](int a, int b, int c) {
        int64_t n = (int64_t{a} * b + c / 2) / c;
        return n < 1 ? 1 : n > 1000000 ? 1000000 : static_cast<int>(n);
    };
    if (w < 0 && h < 0) { w = image->w; h = image->h; }
    else if (w < 0) w = h ? in_proportion(h, image->w, image->h) : 0;
    else if (h < 0) h = w ? in_proportion(w, image->h, image->w) : 0;
    int x0 = imax(x, clip_x0), x1 = imin(x + w, clip_x1), y0 = imax(y, clip_y0), y1 = imin(y + h, clip_y1);
    if (x0 >= x1 || y0 >= y1) return;
    touched(x0, y0, x1, y1);
    const uint32_t *ready = image_at_size(image, w, h);
    for (int py = y0; py < y1; py++) {
        uint32_t *to = back + py * width;
        const uint32_t *row = ready ? ready + int64_t{py - y} * w : image->pixels + int64_t{py - y} * image->h / h * image->w;
        for (int px = x0; px < x1; px++) {
            uint32_t c = row[ready ? px - x : int64_t{px - x} * image->w / w], alpha = c >> 24;
            if (alpha == 255) to[px] = c & 0xFFFFFF;
            else if (alpha) to[px] = mix(to[px], c, alpha);
        }
    }
}

bool gfx_image(int x, int y, const char *name, int w, int h) {
    Image *image = known_image(name, nullptr);
    gfx_image(x, y, image, w, h);
    return image;
}

uint32_t gfx_get(int x, int y) {
    if (!back || x < 0 || y < 0 || x >= width || y >= height) return 0;
    return back[y * width + x] & 0xFFFFFF;
}

void gfx_line(int x0, int y0, int x1, int y1, uint32_t c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    touched(imax(imin(x0, x1), clip_x0), imax(imin(y0, y1), clip_y0), imin(imax(x0, x1) + 1, clip_x1), imin(imax(y0, y1) + 1, clip_y1));
    for (;;) {
        dot(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void gfx_ellipse(int x, int y, int w, int h, uint32_t c, bool fill) {
    if (w <= 0 || h <= 0) return;
    // Work in half-pixels so even sizes stay symmetrical.
    int64_t W = w, H = h;
    auto half_width = [&](int row) -> int {
        int64_t dy = 2 * int64_t{row} + 1 - H;
        if (dy <= -H || dy >= H) return 0;
        // Largest n with a pixel centre at distance (2n-1 or 2n) inside the curve.
        int lo = 0, hi = w / 2 + 1;
        while (lo + 1 < hi) {
            int mid = (lo + hi) / 2;
            int64_t dx = 2 * int64_t{mid} - (w % 2 ? 0 : 1);
            if (dx * dx * H * H + dy * dy * W * W <= W * W * H * H) lo = mid; else hi = mid;
        }
        return lo;
    };
    int prev = 0;
    for (int row = 0; row < h; row++) {
        int n = half_width(row);
        int left = x + w / 2 - n, right = x + (w - 1) / 2 + n;
        if (fill) {
            gfx_rect(left, y + row, right - left + 1, 1, 0, c);
        } else {
            int next = row + 1 < h ? half_width(row + 1) : 0;
            int inner = imin(prev, next);
            int run = imax(n - inner, 1);
            gfx_rect(left, y + row, run, 1, 0, c);
            gfx_rect(right - run + 1, y + row, run, 1, 0, c);
        }
        prev = n;
    }
}

void gfx_font(Font f, int size) { font = {f, size < 0 ? 0 : size}; }
FontState gfx_font_now() { return font; }
int gfx_text_height(int scale) { return line_height(scale); }

static void draw_glyph(const Glyph *g, int x, int baseline, uint32_t c) {
    int gx = x + g->x, gy = baseline + g->y;
    int x0 = imax(gx, clip_x0), x1 = imin(gx + g->width, clip_x1);
    int y0 = imax(gy, clip_y0), y1 = imin(gy + g->height, clip_y1);
    touched(x0, y0, x1, y1);
    for (int py = y0; py < y1; py++) {
        const uint8_t *alpha = g->alpha + (py - gy) * g->width - gx;
        uint32_t *line = back + py * width;
        for (int px = x0; px < x1; px++) if (alpha[px]) line[px] = mix(line[px], c, alpha[px]);
    }
}

void gfx_symbol(int x, int y, Symbol s, int size, uint32_t color) {
    draw_glyph(font_glyph(FONT_SYMBOLS, size, static_cast<char>(s)), x, y + size, color);
}
int gfx_symbol_width(Symbol s, int size) { return font_glyph(FONT_SYMBOLS, size, static_cast<char>(s))->advance; }

void gfx_text(int x, int y, const char *s, size_t n, uint32_t c, int size) {
    int left = x, line = line_height(size), letters = (font.size ? font.size : LETTERS) * size;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') { x = left; y += line; continue; }
        if ((s[i] & 0xC0) == 0x80) continue;        // the rest of a letter that was drawn as '?'
        const Glyph *g = font_glyph(font.font, letters, s[i]);
        draw_glyph(g, x, y + line * 13 / 16, c);
        x += g->advance;
    }
}

int gfx_text_width(const char *s, size_t n, int size) {
    int widest = 0, x = 0, letters = (font.size ? font.size : LETTERS) * size;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') { x = 0; continue; }
        if ((s[i] & 0xC0) == 0x80) continue;
        x += font_glyph(font.font, letters, s[i])->advance;
        if (x > widest) widest = x;
    }
    return widest;
}
