#include "fonts.h"
#include "scone.h"
#include "sys.h"

// The console server. It owns the screen, the terminal's text, the mouse pointer
// and the queue of input events. Drivers send it keys and mouse movement;
// programs ask it to print, to read events, or to show graphics.
//
// It never waits for anyone: it only replies and notifies. That way no program
// or driver can freeze it.

namespace {

// The real screen.
volatile uint32_t *screen;
int width, height, stride;
int rshift, gshift, bshift;

// Text. A cell is: character | colour << 8 | inverted << 12.
uint16_t *cells, *shown;
int cols, rows, scale = 1;
int cx, cy;
uint16_t color = 7;
bool dirty;
uint64_t last_flush;

enum { NORMAL, ESCAPE, CSI } esc_state;
int esc_args[4], esc_count;

constexpr uint32_t BACKGROUND = 0x11131a;
constexpr uint32_t palette[16] = {
    0x3b4048, 0xe06c75, 0x98c379, 0xe5c07b, 0x61afef, 0xc678dd, 0x56b6c2, 0xd7dae0,
    0x6b717d, 0xff8a93, 0xb5e890, 0xffd98f, 0x82c4ff, 0xe08cf5, 0x74d7e4, 0xffffff,
};

uint32_t native(uint32_t c) {
    return ((c >> 16) & 255) << rshift | ((c >> 8) & 255) << gshift | (c & 255) << bshift;
}

// Each character's space, before scaling. Roboto Mono at 15 pixels is 9 wide.
constexpr int CELL_W = 9, CELL_H = 19, FONT_SIZE = 15, BASELINE = 15;

void draw_cell(int col, int row, uint16_t cell) {
    uint32_t fg = palette[(cell >> 8) & 15], bg = BACKGROUND;
    if (cell & 0x1000) { uint32_t t = fg; fg = bg; bg = t; }
    int w = CELL_W * scale, h = CELL_H * scale;
    const Glyph *g = font_glyph(FONT_MONO, FONT_SIZE * scale, static_cast<char>(cell & 255));
    volatile uint32_t *line = screen + row * h * stride + col * w;
    uint32_t plain = native(bg);
    for (int y = 0; y < h; y++, line += stride) {
        int gy = y - BASELINE * scale - g->y;
        const uint8_t *alpha = gy >= 0 && gy < g->height ? g->alpha + gy * g->width : nullptr;
        for (int x = 0; x < w; x++) {
            int gx = x - g->x;
            uint8_t a = alpha && gx >= 0 && gx < g->width ? alpha[gx] : 0;
            line[x] = a ? native(mix(bg, fg, a)) : plain;
        }
    }
}

void redraw_all() {
    uint32_t bg = native(BACKGROUND);
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) screen[y * stride + x] = bg;
    for (int i = 0; i < cols * rows; i++) shown[i] = 0xFFFF;
    dirty = true;
}

void newline() {
    cx = 0;
    if (++cy < rows) return;
    cy = rows - 1;
    memmove(cells, cells + cols, static_cast<size_t>(cols * (rows - 1)) * 2);
    for (int i = 0; i < cols; i++) cells[(rows - 1) * cols + i] = ' ' | 7 << 8;
}

void put(char c) {
    if (esc_state == ESCAPE) {
        esc_state = c == '[' ? CSI : NORMAL;
        esc_count = 0;
        esc_args[0] = 0;
        return;
    }
    if (esc_state == CSI) {
        if (c >= '0' && c <= '9') {
            if (esc_args[esc_count] < 1000) esc_args[esc_count] = esc_args[esc_count] * 10 + (c - '0');
        } else if (c == ';') {
            if (esc_count < 3) esc_args[++esc_count] = 0;
        } else {
            esc_state = NORMAL;
            if (c == 'm') {
                for (int i = 0; i <= esc_count; i++) {
                    int a = esc_args[i];
                    if (a == 0 || a == 39) color = 7;
                    else if (a >= 30 && a <= 37) color = static_cast<uint16_t>(a - 30);
                    else if (a >= 90 && a <= 97) color = static_cast<uint16_t>(a - 82);
                }
            } else if (c == 'J') {
                for (int i = 0; i < cols * rows; i++) cells[i] = ' ' | 7 << 8;
            } else if (c == 'H') {
                cx = cy = 0;
            }
        }
        return;
    }
    switch (c) {
    case '\x1b': esc_state = ESCAPE; return;
    case '\n': newline(); return;
    case '\r': cx = 0; return;
    case '\b':
        if (cx > 0) cx--;
        else if (cy > 0) { cy--; cx = cols - 1; }
        return;
    case '\t': do put(' '); while (cx % 4); return;
    default: break;
    }
    if ((c & 0xC0) == 0x80) return;     // UTF-8 continuation: the lead byte drew a '?'
    cells[cy * cols + cx] = static_cast<uint16_t>(static_cast<uint8_t>(c) | color << 8);
    if (++cx == cols) newline();
}

// ---- graphics ----

int gfx_pid;                // the program drawing now, if any
uint32_t *picture;          // shared with it

int mouse_x, mouse_y, mouse_buttons;
bool cursor_visible;

constexpr int CURSOR_W = 11, CURSOR_H = 17;
constexpr const char *cursor_art[CURSOR_H] = {
    "X          ", "XX         ", "X.X        ", "X..X       ", "X...X      ", "X....X     ",
    "X.....X    ", "X......X   ", "X.......X  ", "X........X ", "X.....XXXXX", "X..X..X    ",
    "X.X X..X   ", "XX  X..X   ", "X    X..X  ", "     X..X  ", "      XX   ",
};

int imax(int a, int b) { return a > b ? a : b; }
int imin(int a, int b) { return a < b ? a : b; }

void copy_out(int x0, int y0, int x1, int y1) {
    x0 = imax(x0, 0); y0 = imax(y0, 0);
    x1 = imin(x1, width); y1 = imin(y1, height);
    bool plain = rshift == 16 && gshift == 8 && bshift == 0;
    for (int y = y0; y < y1; y++) {
        volatile uint32_t *d = screen + y * stride;
        const uint32_t *s = picture + y * width;
        if (plain) for (int x = x0; x < x1; x++) d[x] = s[x];
        else for (int x = x0; x < x1; x++) d[x] = native(s[x]);
    }
}

void draw_cursor() {
    if (!cursor_visible) return;
    for (int y = 0; y < CURSOR_H; y++)
        for (int x = 0; x < CURSOR_W; x++) {
            char c = cursor_art[y][x];
            int px = mouse_x + x, py = mouse_y + y;
            if (c != ' ' && px >= 0 && py >= 0 && px < width && py < height)
                screen[py * stride + px] = native(c == 'X' ? 0x000000 : 0xffffff);
        }
}

void flush_text() {
    if (!cells || !dirty || gfx_pid) return;
    dirty = false;
    for (int i = 0; i < cols * rows; i++) {
        uint16_t c = cells[i];
        if (i == cy * cols + cx) c |= 0x1000;
        if (c != shown[i]) {
            draw_cell(i % cols, i / cols, c);
            shown[i] = c;
        }
    }
    last_flush = uptime_ms();
}

void gfx_stop() {
    if (!gfx_pid) return;
    gfx_pid = 0;
    syscall(SYS_SHM_UNMAP, as_arg(picture));
    picture = nullptr;
    cursor_visible = false;
    redraw_all();
}

int64_t gfx_start(int pid) {
    if (!cells) return E_INVALID;
    gfx_stop();
    void *address;
    int64_t id = syscall(SYS_SHM_CREATE, static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4, as_arg(&address));
    if (id < 0) return id;
    syscall(SYS_SHM_SHARE, static_cast<uint64_t>(id), static_cast<uint64_t>(pid));
    picture = static_cast<uint32_t *>(address);
    gfx_pid = pid;
    return id;
}

// ---- input events ----

constexpr unsigned QUEUE = 256;
Event queue[QUEUE];
unsigned head, tail;
int foreground;             // gets told about Ctrl+C
int foreground_set_by;      // gets told about Ctrl+backslash
int reader;                 // a program waiting for an event
uint64_t reader_deadline;

void push(const Event &e) {
    // Merge consecutive mouse moves so a slow program doesn't fall behind.
    if (e.type == Event::MOUSE && head != tail) {
        Event &last = queue[(head - 1) % QUEUE];
        if (last.type == Event::MOUSE && last.buttons == e.buttons) { last = e; return; }
    }
    if (head - tail == QUEUE) return;
    queue[head++ % QUEUE] = e;
}

// Answer the waiting reader if there's an event for it, or its time is up.
void serve_reader() {
    if (!reader) return;
    Message m;
    m.size = 0;
    m.type = MSG_READ_EVENT;
    m.a[0] = Event::NONE;
    if (head != tail) {
        const Event &e = queue[tail % QUEUE];
        m.a[0] = e.type;
        m.a[1] = e.type == Event::KEY ? e.key : e.x;
        m.a[2] = e.y;
        m.a[3] = e.buttons;
    } else if (uptime_ms() < reader_deadline) return;
    // If the reader has gone, the event stays for the next one.
    if (sys_reply(reader, &m) == 0 && head != tail) tail++;
    reader = 0;
}

// ---- text for the serial driver ----

constexpr unsigned SERIAL_BUFFER = 32768;
char serial_text[SERIAL_BUFFER];
unsigned serial_head, serial_tail;
int serial_pid;             // the driver, if it's waiting for text
bool serial_known;          // has it ever asked?
int writers[16];            // programs whose writes we answer once there's room
int writer_count;

void serial_add(char c) {
    if (serial_head - serial_tail == SERIAL_BUFFER) serial_tail++;      // drop the oldest
    serial_text[serial_head++ % SERIAL_BUFFER] = c;
}

void serve_serial() {
    if (serial_pid && serial_head != serial_tail) {
        Message m;
        m.type = MSG_SERIAL_TEXT;
        unsigned n = 0;
        while (n < sizeof m.data && serial_tail + n != serial_head) {
            m.data[n] = serial_text[(serial_tail + n) % SERIAL_BUFFER];
            n++;
        }
        m.size = static_cast<int32_t>(n);
        int64_t r = sys_reply(serial_pid, &m);
        if (r == 0) { serial_tail += n; serial_pid = 0; }
        else if (r == E_DEAD) { serial_pid = 0; serial_known = false; }
        // Otherwise it's busy sending us a key: try again after taking that.
    }
    // Writing faster than the serial port can keep up means waiting for it.
    if (!serial_known || serial_head - serial_tail < SERIAL_BUFFER / 2) {
        Message m;
        m.type = MSG_WRITE;
        m.size = 0;
        while (writer_count) sys_reply(writers[--writer_count], &m);
    }
}

void write_text(const Message &m) {
    for (int i = 0; i < m.size; i++) {
        serial_add(m.data[i]);
        if (cells) put(m.data[i]);
    }
    dirty = true;
    if (writer_count == 16) {
        Message r = m;
        sys_reply(m.from, &r);
    } else writers[writer_count++] = m.from;
}

void open_screen() {
    SystemInfo i = sys_info();
    if (!i.fb_address) return;
    int64_t address = syscall(SYS_MAP_PHYS, i.fb_address, uint64_t{i.fb_pitch} * i.fb_height);
    if (address < 0) return;
    screen = reinterpret_cast<volatile uint32_t *>(address);
    width = static_cast<int>(i.fb_width);
    height = static_cast<int>(i.fb_height);
    stride = static_cast<int>(i.fb_pitch / 4);
    rshift = i.fb_red_shift;
    gshift = i.fb_green_shift;
    bshift = i.fb_blue_shift;
    scale = width >= 2560 ? 2 : 1;
    cols = width / (CELL_W * scale);
    rows = height / (CELL_H * scale);
    size_t bytes = static_cast<size_t>(cols * rows) * 2;
    cells = static_cast<uint16_t *>(kmalloc(bytes));
    shown = static_cast<uint16_t *>(kmalloc(bytes));
    if (!cells || !shown) { cells = nullptr; return; }
    for (int c = 0; c < cols * rows; c++) cells[c] = ' ' | 7 << 8;
    mouse_x = width / 2;
    mouse_y = height / 2;
    redraw_all();
}

void handle(Message &m) {
    bool answer = true;
    int from = m.from;
    switch (m.type) {
    case MSG_WRITE: write_text(m); return;
    case MSG_READ_EVENT:
        if (reader && reader != from) { reader_deadline = 0; tail = head; serve_reader(); }
        reader = from;
        reader_deadline = uptime_ms() + static_cast<uint64_t>(m.a[0] < 0 ? 0 : m.a[0]);
        return;
    case MSG_CLEAR_EVENTS: tail = head; break;
    case MSG_FOREGROUND:
        foreground = static_cast<int>(m.a[0]);
        foreground_set_by = from;
        // Whatever was running has stopped, perhaps without tidying up.
        if (gfx_pid && gfx_pid != foreground) gfx_stop();
        break;
    case MSG_GFX_BEGIN: m.a[0] = gfx_start(from); break;
    case MSG_GFX_FLUSH:
        if (from != gfx_pid) { m.a[0] = E_DENIED; break; }
        copy_out(0, 0, width, height);
        draw_cursor();
        m.a[0] = 0;
        break;
    case MSG_GFX_CURSOR:
        if (from != gfx_pid) break;
        if (cursor_visible) copy_out(mouse_x, mouse_y, mouse_x + CURSOR_W, mouse_y + CURSOR_H);
        cursor_visible = m.a[0];
        draw_cursor();
        break;
    case MSG_GFX_END: if (from == gfx_pid) gfx_stop(); break;
    case MSG_MOUSE_WHERE: m.a[0] = mouse_x; m.a[1] = mouse_y; break;
    case MSG_KEY:
        answer = false;
        if (m.a[0] == 3 && foreground) sys_notify(foreground, N_INTERRUPT);
        if (m.a[0] == 28 && foreground_set_by && foreground != foreground_set_by) sys_notify(foreground_set_by, N_KILL);
        else push({Event::KEY, static_cast<int>(m.a[0]), 0, 0, 0});
        break;
    case MSG_MOUSE:
        answer = false;
        if (!width) break;
        if (cursor_visible) copy_out(mouse_x, mouse_y, mouse_x + CURSOR_W, mouse_y + CURSOR_H);
        mouse_x = imax(0, imin(width - 1, mouse_x + static_cast<int>(m.a[0])));
        mouse_y = imax(0, imin(height - 1, mouse_y + static_cast<int>(m.a[1])));
        mouse_buttons = static_cast<int>(m.a[2]);
        draw_cursor();
        if (gfx_pid) push({Event::MOUSE, 0, mouse_x, mouse_y, mouse_buttons});
        break;
    case MSG_SERIAL_READY:
        answer = false;
        serial_pid = from;
        serial_known = true;
        break;
    default: break;
    }
    if (answer) sys_reply(from, &m);
}

// How long until something needs doing even if no message comes.
int64_t next_timeout() {
    uint64_t now = uptime_ms(), wait = 1000000;
    if (dirty && !gfx_pid) wait = last_flush + 16 > now ? last_flush + 16 - now : 0;
    if (reader && (reader_deadline <= now || reader_deadline - now < wait)) wait = reader_deadline <= now ? 0 : reader_deadline - now;
    if (serial_pid && serial_head != serial_tail && wait > 4) wait = 4;
    return static_cast<int64_t>(wait);
}

}

int main(int, char **) {
    open_screen();
    for (;;) {
        Message m;
        if (sys_recv(ANYONE, &m, next_timeout()) == 0) handle(m);
        serve_reader();
        serve_serial();
        if (dirty && uptime_ms() - last_flush >= 16) flush_text();
    }
}
