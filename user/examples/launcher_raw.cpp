// launcher.cpp with nothing underneath it.
//
// This isn't part of the build: it's here to read. It does the same job as
// programs/launcher.cpp, but without ui.h, scone.h, the startup code or the fonts.
// All it has is abi.h, which is only the numbers that the kernel and the servers
// understand, and a table of 8 x 16 pixel letters.
//
// Every section says which part of the toolkit normally does that work for you.

#include "abi.h"                            // shared/abi.h
#include "../../kernel/src/font.h"          // the kernel's crash screen font

typedef unsigned long size_t;


// ---- 1. Asking the kernel for something -------------------- (lib/sys.h) ----
//
// A program can't touch hardware or other programs. All it can do is put a number
// in rax, some values in other registers, and interrupt itself with int 0x80. The
// CPU switches to the kernel, which looks at rax to see what we want.

static long syscall(long number, long a = 0, long b = 0, long c = 0) {
    long result;
    __asm__ volatile ("int $0x80" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c) : "memory");
    return result;
}


// ---- 2. The C library ----------------------------------- (shared/klib.cpp) ----
//
// There isn't one. The compiler itself expects memcpy and memset to exist, because
// it turns things like `Message m = {}` into calls to them.

extern "C" void *memcpy(void *to, const void *from, size_t n) {
    void *start = to;
    __asm__ volatile ("rep movsb" : "+D"(to), "+S"(from), "+c"(n) : : "memory");
    return start;
}
extern "C" void *memset(void *to, int value, size_t n) {
    void *start = to;
    __asm__ volatile ("rep stosb" : "+D"(to), "+c"(n) : "a"(value) : "memory");
    return start;
}

static int length(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

// Adds text to the end of a buffer. Returns the new end.
static char *add(char *end, const char *s) {
    while (*s) *end++ = *s++;
    *end = '\0';
    return end;
}

// Adds a number, at least `digits` long. This is what %02lu does.
static char *add(char *end, unsigned long n, int digits) {
    char backwards[20];
    int count = 0;
    while (n || count < digits) { backwards[count++] = static_cast<char>('0' + n % 10); n /= 10; }
    while (count) *end++ = backwards[--count];
    *end = '\0';
    return end;
}


// ---- 3. Talking to the console server ---------------- (lib/terminal.cpp) ----
//
// Printing, keys, the mouse and the screen all belong to another process. We send
// it a 512-byte message and sleep until its answer replaces ours.

static long console;            // its process id

static long find_console() {
    // init is always process 1, and knows where the servers are.
    Message m = {};
    m.type = MSG_LOOKUP;
    m.size = 8;
    memcpy(m.data, "console", 8);
    syscall(SYS_CALL, INIT_PID, reinterpret_cast<long>(&m));
    return m.a[0];
}

static Message ask(int type, long a = 0) {
    Message m = {};
    m.type = type;
    m.a[0] = a;
    // The toolkit would look for the new console if this one had crashed. We give up.
    if (syscall(SYS_CALL, console, reinterpret_cast<long>(&m)) < 0) syscall(SYS_EXIT, 1);
    return m;
}

static void print(const char *s) {
    Message m = {};
    m.type = MSG_WRITE;
    m.size = length(s);         // must fit in one message: 460 bytes
    memcpy(m.data, s, static_cast<size_t>(m.size));
    syscall(SYS_CALL, console, reinterpret_cast<long>(&m));
}


// ---- 4. Pixels ---------------------------------------------- (lib/gfx.cpp) ----
//
// The console gives us a block of memory that we both can see. One uint32_t is one
// pixel, 0xRRGGBB, left to right and top to bottom. That's all graphics is.

static uint32_t *pixels;
static int screen_w, screen_h;

static bool open_screen() {
    Message m = ask(MSG_GFX_BEGIN);                     // -> an id for the memory
    if (m.a[0] <= 0) return false;
    long address = syscall(SYS_SHM_MAP, m.a[0]);        // -> where we can see it
    if (address < 0) return false;
    pixels = reinterpret_cast<uint32_t *>(address);
    ask(MSG_GFX_CURSOR, 1);
    return true;
}

static void pixel(int x, int y, uint32_t color) {
    // Without this check, drawing off the edge would write over other memory, or
    // crash us.
    if (x < 0 || y < 0 || x >= screen_w || y >= screen_h) return;
    pixels[y * screen_w + x] = color;
}

static void rect(int x, int y, int w, int h, uint32_t color) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) pixel(i, j, color);
}

static void outline(int x, int y, int w, int h, uint32_t color) {
    rect(x, y, w, 1, color);
    rect(x, y + h - 1, w, 1, color);
    rect(x, y, 1, h, color);
    rect(x + w - 1, y, 1, h, color);
}

static void circle(int cx, int cy, int r, uint32_t color) {
    // Pythagoras: a pixel is in the circle if x^2 + y^2 is less than r^2.
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x * x + y * y < r * r) pixel(cx + x, cy + y, color);
}

// ---- 5. Letters ------------------------- (lib/fonts.cpp and stb_truetype) ----
//
// Each letter is 16 bytes, one per row, and each bit is a pixel. Roboto's letters
// are curves instead, and turning those into smooth pixels takes 5000 lines.

static void text(int x, int y, const char *s, uint32_t color, int scale = 1) {
    for (; *s; s++, x += 8 * scale) {
        if (*s < 32 || *s > 126) continue;
        const uint8_t *rows = font_8x16[*s - 32];
        for (int row = 0; row < 16; row++)
            for (int column = 0; column < 8; column++)
                if (rows[row] & (0x80 >> column)) rect(x + column * scale, y + row * scale, scale, scale, color);
    }
}


// ---- 6. Running another program ---------------------- (lib/terminal.cpp) ----

static void run(const char *line, bool pause) {
    // The new process's argv, as one block: "shell\0-c\0paint\0"
    char args[128];
    char *end = add(args, "shell") + 1;
    end = add(end, "-c") + 1;
    end = add(end, line) + 1;
    long pid = syscall(SYS_SPAWN, reinterpret_cast<long>("shell"), reinterpret_cast<long>(args), end - args);
    if (pid < 0) return;

    ask(MSG_FOREGROUND, pid);           // Ctrl+C goes to it. This also takes the screen from us.
    syscall(SYS_START, pid);

    // Sleep until it ends. The kernel wakes us with a message that isn't from
    // anyone, with a bit set for each kind of thing that has happened.
    Exit how;
    while (syscall(SYS_WAIT, reinterpret_cast<long>(&how)) != pid) {
        Message m;
        if (syscall(SYS_RECV, ANYONE, reinterpret_cast<long>(&m), FOREVER) < 0) continue;
        if (m.from == KERNEL_PID && m.a[0] & N_KILL) syscall(SYS_KILL, pid);    // Ctrl+backslash
    }

    SystemInfo me;
    syscall(SYS_INFO, reinterpret_cast<long>(&me));
    ask(MSG_FOREGROUND, me.pid);
    if (pause) {
        print("[press any key to go back]\n");
        while (ask(MSG_READ_EVENT, 3600 * 1000).a[0] != 1) {}       // 1 is a key, 2 is the mouse
    }

    // Our turn with the screen ended, so give back the memory and start again.
    syscall(SYS_SHM_UNMAP, reinterpret_cast<long>(pixels));
    if (!open_screen()) syscall(SYS_EXIT, 1);
}


// ---- 7. The window ------------------------------------------- (lib/ui.cpp) ----
//
// There's no such thing as a window or a button. There are rectangles, and we have
// to remember where we drew them so we can tell if the mouse is in one.

struct App {
    const char *name, *label;
    uint32_t color;
    bool text;
};
static const App apps[] = {
    {"paint", "Paint", 0xE05561, false},
    {"example", "Quiz", 0x8CC265, true},
    {"qtdemo", "St demo", 0x4AA5F0, false},
    {"ps", "Processes", 0xE5C07B, true},
};

struct Box { int x, y, w, h; };
static bool in(Box b, int x, int y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }

// The toolkit works all these positions out. Here, somebody added them up.
constexpr int WIDTH = 380, HEIGHT = 268, TITLE = 26;
static int win_x, win_y;                    // the top left, under the title bar

static Box app_box(int i) { return {win_x + 12 + i % 2 * 182, win_y + 40 + i / 2 * 72, 174, 64}; }
static Box input_box() { return {win_x + 12, win_y + 188, 356, 30}; }
static Box close_box() { return {win_x + 12, win_y + 226, 356, 30}; }
static Box title_box() { return {win_x, win_y - TITLE, WIDTH, TITLE}; }
static Box x_box() { return {win_x + WIDTH - 26, win_y - TITLE, 26, TITLE}; }

static unsigned long uptime() {
    SystemInfo info;
    syscall(SYS_INFO, reinterpret_cast<long>(&info));
    return info.uptime_ms;
}

static void draw(int mouse_x, int mouse_y, bool button_down, const char *command) {
    rect(0, 0, screen_w, screen_h, 0x1B2B3A);                                       // desktop
    rect(win_x + 4, win_y - TITLE + 4, WIDTH + 2, HEIGHT + TITLE + 2, 0x101820);    // shadow
    rect(win_x - 1, win_y - TITLE - 1, WIDTH + 2, HEIGHT + TITLE + 2, 0xC162DE);    // border and title
    rect(win_x, win_y, WIDTH, HEIGHT, 0x1E2430);
    text(win_x + 8, win_y - TITLE + 5, "Launcher", 0xFFFFFF);
    text(win_x + WIDTH - 18, win_y - TITLE + 5, "x", 0xFFFFFF);

    char line[40];
    unsigned long s = uptime() / 1000;
    char *end = add(line, "Up for ");
    end = add(end, s / 60, 1);
    end = add(end, ":");
    add(end, s % 60, 2);
    text(win_x + 12, win_y + 14, line, 0xD7DAE0);

    for (int i = 0; i < 4; i++) {
        Box b = app_box(i);
        rect(b.x, b.y, b.w, b.h, in(b, mouse_x, mouse_y) ? 0x3A4454 : 0x2A3240);
        circle(b.x + 32, b.y + 32, 20, apps[i].color);
        char letter[2] = {apps[i].label[0], '\0'};
        text(b.x + 24, b.y + 16, letter, 0x11131A, 2);
        text(b.x + 64, b.y + 24, apps[i].label, 0xFFFFFF);
    }

    Box b = input_box();
    rect(b.x, b.y, b.w, b.h, 0xFFFFFF);
    outline(b.x, b.y, b.w, b.h, 0x3B6EA5);
    int n = length(command);
    if (n) text(b.x + 6, b.y + 7, command, 0x20242C);
    else text(b.x + 6, b.y + 7, "or type a command and press Enter", 0x8A93A0);
    rect(b.x + 6 + n * 8, b.y + 7, 2, 16, 0x3B6EA5);                                // caret

    b = close_box();
    bool over = in(b, mouse_x, mouse_y);
    rect(b.x, b.y, b.w, b.h, over ? button_down ? 0xC5D3E6 : 0xE3ECF7 : 0xFFFFFF);
    outline(b.x, b.y, b.w, b.h, 0x9AA5B4);
    text(b.x + (b.w - 5 * 8) / 2, b.y + 7, "Close", 0x20242C);

    ask(MSG_GFX_FLUSH);         // nothing is visible until the console copies it to the screen
}


// ---- 8. The program ------------------------------------------------------------

static void launcher() {
    console = find_console();
    SystemInfo info;
    syscall(SYS_INFO, reinterpret_cast<long>(&info));
    screen_w = static_cast<int>(info.fb_width);
    screen_h = static_cast<int>(info.fb_height);
    if (!console || !open_screen()) return;
    win_x = (screen_w - WIDTH) / 2;
    win_y = (screen_h - HEIGHT + TITLE) / 2;

    Message where = ask(MSG_MOUSE_WHERE);
    int mouse_x = static_cast<int>(where.a[0]), mouse_y = static_cast<int>(where.a[1]);
    bool was_down = false, dragging = false, close_pressed = false;
    int grab_x = 0, grab_y = 0;
    char command[40] = "";                  // as many letters as fit in the box
    int typed = 0;

    for (;;) {
        draw(mouse_x, mouse_y, was_down, command);

        // Sleep until something happens, or for a second, to update the clock.
        Message e = ask(MSG_READ_EVENT, 1000);

        if (e.a[0] == 1) {                                  // a key
            long key = e.a[1];
            if (key == 27 || key == 3) break;               // Esc or Ctrl+C
            if (key == '\b' && typed) command[--typed] = '\0';
            if (key >= 32 && key <= 126 && typed < 39) {
                command[typed++] = static_cast<char>(key);
                command[typed] = '\0';
            }
            if (key == '\n' && typed) {
                run(command, true);
                command[typed = 0] = '\0';
            }
        }

        if (e.a[0] == 2) {                                  // the mouse
            mouse_x = static_cast<int>(e.a[1]);
            mouse_y = static_cast<int>(e.a[2]);
            // We're only told what the button is doing now. Noticing that it has
            // changed is what makes a click.
            bool down = e.a[3] & 1, pressed = down && !was_down, released = !down && was_down;
            was_down = down;

            if (pressed && in(x_box(), mouse_x, mouse_y)) break;
            if (pressed && in(title_box(), mouse_x, mouse_y)) {
                dragging = true;
                grab_x = mouse_x - win_x;
                grab_y = mouse_y - win_y;
            }
            if (dragging) {
                win_x = mouse_x - grab_x;
                win_y = mouse_y - grab_y;
                if (win_y < TITLE) win_y = TITLE;
            }
            if (released) dragging = false;

            for (int i = 0; i < 4; i++)
                if (pressed && in(app_box(i), mouse_x, mouse_y)) {
                    run(apps[i].name, apps[i].text);
                    was_down = false;       // it was let go while the other program was open
                }

            // A proper button only counts if you press and let go on it.
            bool on_close = in(close_box(), mouse_x, mouse_y);
            if (pressed) close_pressed = on_close;
            if (released && close_pressed && on_close) break;
        }
    }
    ask(MSG_GFX_END);
}


// ---- 9. Before main ---------------------------------------- (lib/start.cpp) ----
//
// main() isn't really where a program starts. The kernel jumps to _start with an
// empty stack. There's nothing to return to, so we have to ask to be ended.

extern "C" [[noreturn, gnu::force_align_arg_pointer]] void _start() {
    launcher();
    for (;;) syscall(SYS_EXIT, 0);
}
