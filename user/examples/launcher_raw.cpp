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
static long window;             // its number for our window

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
constexpr int WIDTH = 380, HEIGHT = 268;

static bool open_window() {
    // What it should look like. The console draws the frame, and moves it by itself.
    WindowSpec spec = {};
    spec.x = spec.y = -1;                               // anywhere
    spec.w = WIDTH;
    spec.h = HEIGHT;
    spec.title_color = 0xD3AC69;
    spec.title_text = 0x15201D;
    spec.shadow = 0x041C19;
    spec.title_height = 37;
    add(spec.title, "Launcher");

    Message m = {};
    m.type = MSG_WINDOW_OPEN;
    m.size = sizeof spec;
    memcpy(m.data, &spec, sizeof spec);
    syscall(SYS_CALL, console, reinterpret_cast<long>(&m));
    window = m.a[0];
    if (window <= 0) return false;
    long address = syscall(SYS_SHM_MAP, m.a[1]);        // the memory's id -> where we can see it
    if (address < 0) return false;
    pixels = reinterpret_cast<uint32_t *>(address);
    return true;
}

static void pixel(int x, int y, uint32_t color) {
    // Without this check, drawing off the edge would write over other memory, or
    // crash us.
    if (x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT) return;
    pixels[y * WIDTH + x] = color;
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
// Each letter is 16 bytes, one per row, and each bit is a pixel. Golos Text's letters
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

static void launch(const char *line) {
    // The new process's argv, as one block: "shell\0-c\0paint\0"
    char args[128];
    char *end = add(args, "shell") + 1;
    end = add(end, "-c") + 1;
    end = add(end, line) + 1;
    long pid = syscall(SYS_SPAWN, reinterpret_cast<long>("shell"), reinterpret_cast<long>(args), end - args);
    if (pid < 0) return;

    // It gets a terminal of its own, which shows up if there's anything to see in it.
    Message m = {};
    m.type = MSG_STARTING;
    m.a[0] = pid;
    m.a[1] = START_TERMINAL;
    m.size = length(line) + 1;
    memcpy(m.data, line, static_cast<size_t>(m.size));
    syscall(SYS_CALL, console, reinterpret_cast<long>(&m));
    syscall(SYS_START, pid);
    // And that's multitasking: we don't wait for it, so both of us are running now.
}


// ---- 7. The window ------------------------------------------- (lib/ui.cpp) ----
//
// The console knows about windows, but not what's in them. There are rectangles, and we have
// to remember where we drew them so we can tell if the mouse is in one.

struct App {
    const char *name, *label;
    uint32_t color;
};
static const App apps[] = {
    {"paint", "Paint", 0x0F766E},
    {"example", "Quiz", 0x0B3B36},
    {"componentmall", "Components", 0x0F766E},
    {"ps", "Processes", 0x0B3B36},
};

struct Box { int x, y, w, h; };
static bool in(Box b, int x, int y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }

// The toolkit works all these positions out. Here, somebody added them up.
static Box app_box(int i) { return {12 + i % 2 * 182, 40 + i / 2 * 72, 174, 64}; }
static Box input_box() { return {12, 188, 356, 30}; }
static Box close_box() { return {12, 226, 356, 30}; }

static unsigned long uptime() {
    SystemInfo info;
    syscall(SYS_INFO, reinterpret_cast<long>(&info));
    return info.uptime_ms;
}

static void draw(int mouse_x, int mouse_y, bool button_down, const char *command) {
    // (The toolkit draws somewhere else first and copies it here when it's done, so
    // that moving another window over this one never shows half a picture.)
    rect(0, 0, WIDTH, HEIGHT, 0xFFFFFF);

    char line[40];
    unsigned long s = uptime() / 1000;
    char *end = add(line, "Up for ");
    end = add(end, s / 60, 1);
    end = add(end, ":");
    add(end, s % 60, 2);
    text(12, 14, line, 0x15201D);

    for (int i = 0; i < 4; i++) {
        Box b = app_box(i);
        rect(b.x, b.y, b.w, b.h, in(b, mouse_x, mouse_y) ? 0xCCD8D4 : 0xE9EFED);
        circle(b.x + 32, b.y + 32, 20, apps[i].color);
        char letter[2] = {apps[i].label[0], '\0'};
        text(b.x + 24, b.y + 16, letter, 0xFFFFFF, 2);
        text(b.x + 64, b.y + 24, apps[i].label, 0x15201D);
    }

    Box b = input_box();
    rect(b.x, b.y, b.w, b.h, 0xFFFFFF);
    outline(b.x, b.y, b.w, b.h, 0x0F766E);
    int n = length(command);
    if (n) text(b.x + 6, b.y + 7, command, 0x15201D);
    else text(b.x + 6, b.y + 7, "or type a command and press Enter", 0x435550);
    rect(b.x + 6 + n * 8, b.y + 7, 2, 16, 0x0F766E);                                // caret

    b = close_box();
    bool over = in(b, mouse_x, mouse_y);
    rect(b.x, b.y, b.w, b.h, over ? button_down ? 0xCCD8D4 : 0xCCD8D4 : 0xD3DFDB);
    outline(b.x, b.y, b.w, b.h, 0x64756F);
    text(b.x + (b.w - 5 * 8) / 2, b.y + 7, "Close", 0x15201D);

    // Nothing is visible until the console hears that it changed, and where.
    Message m = {};
    m.type = MSG_WINDOW_FLUSH;
    m.a[0] = window;
    m.a[3] = WIDTH;
    m.a[4] = HEIGHT;
    syscall(SYS_CALL, console, reinterpret_cast<long>(&m));
}


// ---- 8. The program ------------------------------------------------------------

static void launcher() {
    console = find_console();
    if (!console || !open_window()) return;

    Message where = ask(MSG_MOUSE_WHERE, window);
    int mouse_x = static_cast<int>(where.a[0]), mouse_y = static_cast<int>(where.a[1]);
    bool was_down = false, close_pressed = false;
    char command[40] = "";                  // as many letters as fit in the box
    int typed = 0;

    for (;;) {
        draw(mouse_x, mouse_y, was_down, command);

        // Sleep until something happens, or for a second, to update the clock.
        Message e = ask(MSG_READ_EVENT, 1000);

        // Programs that ended keep their number until we've asked about them.
        Exit how;
        while (syscall(SYS_WAIT, reinterpret_cast<long>(&how)) > 0) {}

        if (e.a[0] == 3) break;                             // the x in the title bar

        if (e.a[0] == 1) {                                  // a key
            long key = e.a[1];
            if (key == 27 || key == 3) break;               // Esc or Ctrl+C
            if (key == '\b' && typed) command[--typed] = '\0';
            if (key >= 32 && key <= 126 && typed < 39) {
                command[typed++] = static_cast<char>(key);
                command[typed] = '\0';
            }
            if (key == '\n' && typed) {
                launch(command);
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

            for (int i = 0; i < 4; i++)
                if (pressed && in(app_box(i), mouse_x, mouse_y)) launch(apps[i].name);

            // A proper button only counts if you press and let go on it.
            bool on_close = in(close_box(), mouse_x, mouse_y);
            if (pressed) close_pressed = on_close;
            if (released && close_pressed && on_close) break;
        }
    }
    ask(MSG_WINDOW_CLOSE, window);
}


// ---- 9. Before main ---------------------------------------- (lib/start.cpp) ----
//
// main() isn't really where a program starts. The kernel jumps to _start with an
// empty stack. There's nothing to return to, so we have to ask to be ended.

extern "C" [[noreturn, gnu::force_align_arg_pointer]] void _start() {
    launcher();
    for (;;) syscall(SYS_EXIT, 0);
}
