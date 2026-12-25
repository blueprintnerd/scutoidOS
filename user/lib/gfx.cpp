#include "fonts.h"
#include "scone.h"
#include "sys.h"

namespace {

Service console = {"console"};
uint32_t *back;            
int width, height;
int clip_x0, clip_y0, clip_x1, clip_y1;
bool cursor_shown;

int imax(int a, int b) { return a > b ? a : b; }
int imin(int a, int b) { return a < b ? a : b; }

Font font = FONT_SANS;

void dot(int x, int y, uint32_t c) {
    if (x >= clip_x0 && x < clip_x1 && y >= clip_y0 && y < clip_y1) back[y * width + x] = c;
}

Message ask(int type, int64_t a = 0) {
    Message m;
    m.type = type;
    m.a[0] = a;
    m.size = 0;
    console.call(&m);
    return m;
}

void find_size() {
    if (width) return;
    SystemInfo i = sys_info();
    width = static_cast<int>(i.fb_width);
    height = static_cast<int>(i.fb_height);
}

void forget() {
    if (back) syscall(SYS_SHM_UNMAP, as_arg(back));
    back = nullptr;
}

}

bool gfx_active() { return back != nullptr; }
int gfx_width() { find_size(); return width; }
int gfx_height() { find_size(); return height; }

bool gfx_begin() {
    if (back) return true;
    find_size();
    Message m = ask(MSG_GFX_BEGIN);
    if (m.a[0] <= 0) return false;
    int64_t address = syscall(SYS_SHM_MAP, static_cast<uint64_t>(m.a[0]));
    if (address < 0) return false;
    back = reinterpret_cast<uint32_t *>(address);
    cursor_shown = false;
    gfx_clip(0, 0, width, height);
    return true;
}

void gfx_end() {
    if (!back) return;
    forget();
    ask(MSG_GFX_END);
}

void gfx_flush() {
    // Refused if the console was restarted, or another program took the screen.
    // The next gfx_begin() starts again.
    if (back && ask(MSG_GFX_FLUSH).a[0] < 0) forget();
}

void gfx_cursor(bool visible) {
    cursor_shown = visible;
    ask(MSG_GFX_CURSOR, visible);
}

void gfx_resume() {
    if (!back) return;
    // The console ended our turn when the other program started, but the memory
    // we were drawing in is still ours. Start a new turn with the same picture.
    uint32_t *old = back;
    bool cursor = cursor_shown;
    int x0 = clip_x0, y0 = clip_y0, x1 = clip_x1, y1 = clip_y1;
    back = nullptr;
    if (gfx_begin()) {
        memcpy(back, old, static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        gfx_clip(x0, y0, x1 - x0, y1 - y0);
        gfx_flush();
        if (cursor) gfx_cursor(true);
    }
    syscall(SYS_SHM_UNMAP, as_arg(old));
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
    int radius_sq = radius * radius;
    int start_x = imax(rect_x, clip_x0);
    int end_x   = imin(rect_x + rect_w, clip_x1);
    int start_y = imax(rect_y, clip_y0);
    int end_y   = imin(rect_y + rect_h, clip_y1);
    int inner_left   = rect_x + radius;
    int inner_right  = rect_x + rect_w - radius - 1;
    int inner_top    = rect_y + radius;
    int inner_bottom = rect_y + rect_h - radius - 1;

    for (int py = start_y; py < end_y; py++) {
        uint32_t *row = back + py * width;
        if (py >= inner_top && py <= inner_bottom) {        // no corners in this row
            for (int px = start_x; px < end_x; px++) row[px] = color;
            continue;
        }
        for (int px = start_x; px < end_x; px++) {
            int dist_x = 0;
            if (px < inner_left) {
                dist_x = inner_left - px;
            } else if (px > inner_right) {
                dist_x = px - inner_right;
            }
            int dist_y = 0;
            if (py < inner_top) {
                dist_y = inner_top - py;
            } else if (py > inner_bottom) {
                dist_y = py - inner_bottom;
            }
            if (dist_x * dist_x + dist_y * dist_y <= radius_sq) {
                row[px] = color;
            }
        }
    }
}

uint32_t gfx_get(int x, int y) {
    if (x < 0 || y < 0 || x >= width || y >= height) return 0;
    return back[y * width + x];
}

void gfx_line(int x0, int y0, int x1, int y1, uint32_t c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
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

void gfx_font(Font f) { font = f; }

void gfx_text(int x, int y, const char *s, size_t n, uint32_t c, int size) {
    int left = x;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') { x = left; y += 16 * size; continue; }
        if ((s[i] & 0xC0) == 0x80) continue;        // the rest of a letter that was drawn as '?'
        const Glyph *g = font_glyph(font, 14 * size, s[i]);
        int gx = x + g->x, gy = y + 13 * size + g->y;
        int x0 = imax(gx, clip_x0), x1 = imin(gx + g->width, clip_x1);
        int y0 = imax(gy, clip_y0), y1 = imin(gy + g->height, clip_y1);
        for (int py = y0; py < y1; py++) {
            const uint8_t *alpha = g->alpha + (py - gy) * g->width - gx;
            uint32_t *line = back + py * width;
            for (int px = x0; px < x1; px++) if (alpha[px]) line[px] = mix(line[px], c, alpha[px]);
        }
        x += g->advance;
    }
}

int gfx_text_width(const char *s, size_t n, int size) {
    int widest = 0, x = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') { x = 0; continue; }
        if ((s[i] & 0xC0) == 0x80) continue;
        x += font_glyph(font, 14 * size, s[i])->advance;
        if (x > widest) widest = x;
    }
    return widest;
}
