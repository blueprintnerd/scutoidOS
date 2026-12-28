#include "console.h"

// Terminals: text, colours and a cursor. The main one fills the screen behind all
// the windows. Others are windows of their own, for programs that were started
// from a window.

Terminal terminals[MAX_TERMINALS];
Terminal *const main_terminal = &terminals[0];

namespace {

// The brand kit's dark theme. It has no blue or purple, so those are its greys and pale teal.
constexpr uint32_t BACKGROUND = 0x0d1513;
constexpr uint32_t palette[16] = {
    0x2f413b, 0xff9d91, 0x63bfb3, 0xe8b85f, 0xa9b8b3, 0xb9d6d0, 0x74cabf, 0xedf3f1,
    0x7f918b, 0xff9d91, 0x74cabf, 0xe8b85f, 0xa9b8b3, 0xb9d6d0, 0x83d2c7, 0xffffff,
};
constexpr uint16_t BLANK = ' ' | 7 << 8;

// Each character's space, before scaling. JetBrains Mono at 13 pixels is 7.8 wide.
constexpr int CELL_W = 8, CELL_H = 21, FONT_SIZE = 13, BASELINE = 15;
constexpr int MARGIN = 16;              // around the text

void draw_cell(Terminal *t, int col, int row, uint16_t cell) {
    uint32_t fg = palette[(cell >> 8) & 15], bg = BACKGROUND;
    if (cell & 0x1000) { uint32_t c = fg; fg = bg; bg = c; }
    int scale = t->scale, w = CELL_W * scale, h = CELL_H * scale, stride = t->window->w;
    const Glyph *g = font_glyph(FONT_MONO, FONT_SIZE * scale, static_cast<char>(cell & 255));
    uint32_t *line = t->window->pixels + (MARGIN + row * h) * stride + MARGIN + col * w;
    for (int y = 0; y < h; y++, line += stride) {
        int gy = y - BASELINE * scale - g->y;
        const uint8_t *alpha = gy >= 0 && gy < g->height ? g->alpha + gy * g->width : nullptr;
        for (int x = 0; x < w; x++) {
            int gx = x - g->x;
            uint8_t a = alpha && gx >= 0 && gx < g->width ? alpha[gx] : 0;
            line[x] = a ? mix(bg, fg, a) : bg;
        }
    }
}

void newline(Terminal *t) {
    t->cx = 0;
    if (++t->cy < t->rows) return;
    t->cy = t->rows - 1;
    memmove(t->cells, t->cells + t->cols, static_cast<size_t>(t->cols * (t->rows - 1)) * 2);
    for (int i = 0; i < t->cols; i++) t->cells[(t->rows - 1) * t->cols + i] = BLANK;
}

enum { NORMAL, ESCAPE, CSI };

void put(Terminal *t, char c) {
    if (t->esc_state == ESCAPE) {
        t->esc_state = c == '[' ? CSI : NORMAL;
        t->esc_count = 0;
        t->esc_args[0] = 0;
        return;
    }
    if (t->esc_state == CSI) {
        int &arg = t->esc_args[t->esc_count];
        if (c >= '0' && c <= '9') {
            if (arg < 1000) arg = arg * 10 + (c - '0');
        } else if (c == ';') {
            if (t->esc_count < 3) t->esc_args[++t->esc_count] = 0;
        } else {
            t->esc_state = NORMAL;
            if (c == 'm') {
                for (int i = 0; i <= t->esc_count; i++) {
                    int a = t->esc_args[i];
                    if (a == 0 || a == 39) t->color = 7;
                    else if (a >= 30 && a <= 37) t->color = static_cast<uint16_t>(a - 30);
                    else if (a >= 90 && a <= 97) t->color = static_cast<uint16_t>(a - 82);
                }
            } else if (c == 'J') {
                for (int i = 0; i < t->cols * t->rows; i++) t->cells[i] = BLANK;
            } else if (c == 'H') {
                t->cx = t->cy = 0;
            }
        }
        return;
    }
    switch (c) {
    case '\x1b': t->esc_state = ESCAPE; return;
    case '\n': newline(t); return;
    case '\r': t->cx = 0; return;
    case '\b':
        if (t->cx > 0) t->cx--;
        else if (t->cy > 0) { t->cy--; t->cx = t->cols - 1; }
        return;
    case '\t': do put(t, ' '); while (t->cx % 4); return;
    default: break;
    }
    if ((c & 0xC0) == 0x80) return;     // UTF-8 continuation: the lead byte drew a '?'
    t->cells[t->cy * t->cols + t->cx] = static_cast<uint16_t>(static_cast<uint8_t>(c) | t->color << 8);
    if (++t->cx == t->cols) newline(t);
}

bool set_up(Terminal *t, int cols, int rows, int scale) {
    *t = {};
    size_t bytes = static_cast<size_t>(cols * rows) * 2;
    if (bytes) {
        t->cells = static_cast<uint16_t *>(kmalloc(bytes));
        t->shown = static_cast<uint16_t *>(kmalloc(bytes));
        if (!t->cells || !t->shown) { kfree(t->cells); kfree(t->shown); t->cells = t->shown = nullptr; return false; }
        for (int i = 0; i < cols * rows; i++) t->cells[i] = BLANK;
    }
    t->cols = cols;
    t->rows = rows;
    t->scale = scale;
    t->color = 7;
    t->used = true;
    return true;
}

void forget(Terminal *t) {
    if (t->window) window_close(t->window);
    kfree(t->cells);
    kfree(t->shown);
    t->used = false;
}

}

// What's typed goes to one program at a time, even if several print.
void terminals_start() {
    int scale = width >= 2560 ? 2 : 1;
    if (!set_up(main_terminal, (width - 2 * MARGIN) / (CELL_W * scale), (height - 2 * MARGIN) / (CELL_H * scale), scale)) set_up(main_terminal, 0, 0, 1);
    ksnprintf(main_terminal->title, sizeof main_terminal->title, "Terminal");
    if (main_terminal->cells) terminal_show(main_terminal);
}

Terminal *terminal_open(const char *title) {
    if (!main_terminal->cells) return main_terminal;        // no screen to put a window on
    for (Terminal &t : terminals) {
        if (t.used) continue;
        if (!set_up(&t, 80, 25, main_terminal->scale)) break;
        ksnprintf(t.title, sizeof t.title, "%s", title);
        return &t;
    }
    return main_terminal;
}

void terminal_show(Terminal *t) {
    if (t->window || !t->cells) return;
    // If it's from a program with a window, such as when that prints something, stay out of the way.
    bool in_front = true;
    for (Client &c : clients) if (c.pid && c.terminal == t && has_window(&c)) in_front = false;
    t->window = open_terminal_window(t, t == main_terminal ? width : t->cols * CELL_W * t->scale + 2 * MARGIN,
                                     t == main_terminal ? height : t->rows * CELL_H * t->scale + 2 * MARGIN, in_front);
    if (t->window) terminal_redraw(t);
}

void terminal_redraw(Terminal *t) {
    if (!t->window) return;
    for (int i = 0; i < t->window->w * t->window->h; i++) t->window->pixels[i] = BACKGROUND;
    for (int i = 0; i < t->cols * t->rows; i++) t->shown[i] = 0xFFFF;
    t->dirty = true;
    damage(t->window, {0, 0, t->window->w, t->window->h});
}

void terminal_write(Terminal *t, const char *s, int n) {
    for (int i = 0; i < n; i++) {
        if (t == main_terminal) serial_add(s[i]);
        if (t->cells) put(t, s[i]);
    }
    t->dirty = true;
    terminal_show(t);
}

void terminal_key(Terminal *t, int key) {
    if (t->ended) { terminal_close(t); return; }
    Client *front = t->foreground ? find_client(t->foreground) : nullptr;
    if (key == 28) {                                        // Ctrl+backslash
        if (front && front->pid != t->leader) syscall(SYS_KILL, static_cast<uint64_t>(front->pid));
        return;
    }
    if (key == 3 && front) {
        sys_notify(front->pid, N_INTERRUPT);
        // A program with windows only looks at events for those.
        if (has_window(front)) { front->events.push({Event::KEY, 3, 0, 0, 0, 0}); return; }
    }
    t->keys.push({Event::KEY, key, 0, 0, 0, 0});
}

void terminal_close(Terminal *t) {
    if (t == main_terminal) return;
    for (Client &c : clients) {
        if (!c.pid || c.terminal != t) continue;
        // Leave programs that have windows of their own.
        if (has_window(&c)) { c.terminal = main_terminal; continue; }
        syscall(SYS_KILL, static_cast<uint64_t>(c.pid));
        c.pid = 0;
    }
    forget(t);
}

void terminal_check(Terminal *t) {
    if (t == main_terminal || !t->used || t->ended) return;
    for (Client &c : clients) if (c.pid && c.terminal == t) return;
    if (!t->window || t->closes_itself) { forget(t); return; }
    const char *text = "\n\x1b[90m[ended: press a key to close]\x1b[0m";
    terminal_write(t, text, static_cast<int>(strlen(text)));
    t->ended = true;
}

bool terminals_draw() {
    bool any = false;
    for (Terminal &t : terminals) {
        if (!t.used || !t.dirty || !t.window) continue;
        t.dirty = false;
        any = true;
        int cursor = t.window == focused && !t.ended ? t.cy * t.cols + t.cx : -1;
        int w = CELL_W * t.scale, h = CELL_H * t.scale;
        for (int row = 0; row < t.rows; row++) {
            int first = t.cols, last = -1;
            for (int col = 0; col < t.cols; col++) {
                int i = row * t.cols + col;
                uint16_t c = t.cells[i];
                if (i == cursor) c |= 0x1000;
                if (c == t.shown[i]) continue;
                draw_cell(&t, col, row, c);
                t.shown[i] = c;
                if (col < first) first = col;
                last = col;
            }
            if (last >= 0) damage(t.window, {MARGIN + first * w, MARGIN + row * h, (last - first + 1) * w, h});
        }
    }
    return any;
}
