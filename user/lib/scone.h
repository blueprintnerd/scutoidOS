#pragma once
#include <stddef.h>
#include <stdint.h>
#include "klib.h"

// What programs use to talk to the user. Under the hood, most of this is
// messages to the console server.

// Every program defines this. Its result is the exit status.
#if !__STDC_HOSTED__
extern "C" int main(int argc, char **argv);
#endif

// ---- text ----
void print(const char *s);
// Print to the terminal. At most 1023 characters per call.
[[gnu::format(printf, 1, 2)]] void kprintf(const char *fmt, ...);
// Understands \n \r \b \t and ANSI colours ("\x1b[31m" ... "\x1b[0m").
void console_write(const char *s, size_t n);
void console_clear();

// ---- input ----
// Keys are plain ASCII, Ctrl+letter is 1..26, and the rest are below.
enum Key : int {
    KEY_UP = 256, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_PAGEUP, KEY_PAGEDOWN,
    KEY_DELETE,
    // Only for PRESS and RELEASE:
    KEY_SHIFT, KEY_CTRL, KEY_ALT, KEY_F1, KEY_F12 = KEY_F1 + 11,
};

struct Event {
    enum Type {
        NONE, KEY, MOUSE,
        CLOSE,              // the x was clicked: tidy up, then gfx_end()
        WINDOWS,            // for a desktop: a window was opened, closed or renamed, or has the keyboard now
        PRESS, RELEASE,     // with WindowStyle.game_keys: a key went down or came up
    } type;
    int key;                // KEY, or PRESS and RELEASE, where it's 'a' even if Shift is down
    int x, y, buttons;      // MOUSE, inside the window; buttons: 1 left, 2 right, 4 middle
    int window;             // which of your windows it's for, or 0 for the terminal
};

// Wait up to timeout_ms for an event (0: just check). A program with a window gets
// what's typed and clicked in that. Without one, it gets what's typed in its terminal.
Event next_event(uint64_t timeout_ms);
// Wait for a key, ignoring the mouse.
int read_key();
void input_clear();
void mouse_position(int *x, int *y);

// Has Ctrl+C been pressed? Long-running commands should ask now and then, and set
// interrupt_requested to false when they stop. Cheap enough to call very often.
extern volatile bool interrupt_requested;
bool check_interrupt();

struct History {
    static constexpr int MAX = 32;
    char *lines[MAX];
    int count;
};

constexpr long READ_INTERRUPTED = -1, READ_EOF = -2;
// Edit a line of text with arrows, Home/End, Delete, and (given a History) up/down.
// Returns its length, READ_INTERRUPTED on Ctrl+C, or READ_EOF on Ctrl+D.
long readline(const char *prompt, char *buf, size_t cap, History *history = nullptr,
              void (*complete)(char *buf, size_t cap) = nullptr);

// ---- time ----
uint64_t uptime_ms();
int64_t unix_time();                // seconds since 1970, or 0 if the date is unknown
void sleep_ms(uint64_t ms);         // returns early if Ctrl+C is pressed

// ---- memory ----
void *kmalloc(size_t size);         // nullptr when out of memory
void kfree(void *p);
void *krealloc(void *p, size_t size);   // changes the size, which may move it. nullptr: no room, and p is still fine
size_t heap_total();
size_t heap_used();

// ---- files ----
// On scone's disk, which is disk.img in QEMU. Paths look like "/photos/cat.png". These return a
// negative number if something goes wrong, and error_text() says what in words.

constexpr int64_t FILE_END = -1;    // as an offset: the end of the file
// Replaces everything in a file. Makes the file if need be.
int64_t save_file(const char *path, const void *data, size_t size);
// Reads a whole file, with a '\0' added at the end. kfree() it afterwards.
char *load_file(const char *path, size_t *size = nullptr, int64_t *error = nullptr);
// Part of a file. Returns how many bytes there were: fewer than `size` at the end.
int64_t read_file(const char *path, void *data, size_t size, int64_t offset = 0);
// Writes over part of a file, or adds to it with FILE_END. Makes the file if need be.
int64_t write_file(const char *path, const void *data, size_t size, int64_t offset);
int64_t delete_file(const char *path);          // or an empty folder
int64_t move_file(const char *from, const char *to);
int64_t make_folder(const char *path);

struct FileInfo {
    char name[256];
    uint64_t size;
    bool folder;
    int64_t modified;               // like unix_time()
    int64_t position, error;        // for next_file()
};
int64_t file_info(const char *path, FileInfo *f);
// Goes through a folder:  FileInfo f = {}; while (next_file("/", &f)) print(f.name);
// f.error says whether it stopped because something went wrong.
bool next_file(const char *folder, FileInfo *f);
int64_t disk_space(uint64_t *total, uint64_t *available);

// Every disk that's attached, counting from 0:  DiskInfo d; for (int i = 0; disk_info(i, &d); i++) ...
enum DiskUse : int {
    DISK_EMPTY,
    DISK_SCONE,                     // the one with your files
    DISK_OTHER,                     // there's something else on it, so scone leaves it alone
};
struct DiskInfo {
    uint64_t size;                  // in bytes
    DiskUse use;
};
bool disk_info(int number, DiskInfo *d);
// Sets up an empty disk for files. Refuses if it isn't empty, or if there's already one with files.
int64_t format_disk(int number);
const char *error_text(int64_t error);

// ---- apps ----
// Everything in user/apps/, from each one's app.json:
//     for (const AppInfo &app : installed_apps) print(app.name);
struct AppInfo {
    const char *id;                 // its folder's name, which is also what you type to start it
    const char *name, *description;
    uint32_t color;                 // its icon is in gfx_icon()
    const char *python;             // where it starts, such as "paint/main.py", or "" if it's in C++
    bool launcher;                  // should a launcher show it?
    bool hidden;                  
};
struct AppList {
    const AppInfo *first;
    int count;
    const AppInfo *begin() const { return first; }
    const AppInfo *end() const { return first + count; }
};
extern const AppList installed_apps;
const AppInfo *find_app(const char *id);        // null if there isn't one
// The ones that couldn't be built. They aren't in installed_apps.
struct LeftOutApp {
    const char *id, *why;
};
struct LeftOutList {
    const LeftOutApp *first;
    int count;
    const LeftOutApp *begin() const { return first; }
    const LeftOutApp *end() const { return first + count; }
};
extern const LeftOutList left_out_apps;
// A file from this app's own folder that isn't code: app_file("levels/one.txt").
// It's built into the program, so it can't change, and there's a '\0' after it.
const char *app_file(const char *name, size_t *size = nullptr);

// Every page in every app's help/ folder, for a help app to show. An app's pages are together:
//     for (const HelpPage &page : help_pages) kprintf("%s: %s\n", page.app->name, page.title);
struct HelpPage {
    const AppInfo *app;             // the one it came with
    const char *title;              // the first line of the file
    const char *text;               // the rest, with a '\n' between lines
};
struct HelpList {
    const HelpPage *first;
    int count;
    const HelpPage *begin() const { return first; }
    const HelpPage *end() const { return first + count; }
};
extern const HelpList help_pages;

// ---- other programs ----
//REMINDER: the app hiding logic is put here
// Starts anything you could type at the prompt, and carries on without waiting:
// launch("paint"). If it prints something, that gets a window of its own.
bool launch(const char *line);
// Another prompt, in a window.
bool open_terminal();

// Run an app and wait for it to end. False if it couldn't start or crashed. argv[0] is its name again.
// Your own window doesn't answer meanwhile, so buttons are better off with launch().
bool run_program(const char *name, int argc, const char *const *argv);
// The same for anything you could type at the prompt: run("paint"), run("echo hi").
// With `pause`, waits for a key afterwards.
bool run(const char *line, bool pause = false);
// run_program() without the waiting.
bool start_program(const char *name, int argc, const char *const *argv);
// Was this program started by that one? For an app only one other app may open:
//     if (!started_by("launcher")) return 1;
// The opener must use run_program() or start_program(). With run() and launch(), the starter is "shell".
bool started_by(const char *name);

// ---- graphics ----
// Each program draws in its own windows, and gfx_flush() shows the result. Colours
// are 0xRRGGBB. ui.h is easier for windows with buttons; this is for drawing it all yourself.

// How a window looks and where it goes. The defaults are fine.
struct WindowStyle {
    int x = -1, y = -1;             // both -1: wherever there's room
    bool fullscreen = false;        // covers the whole screen, with no title bar
    bool desktop = false;           // the same, but behind all the other windows. There can only be one
    int dock = 0;                   // for a desktop: the bottom this many pixels stay in front of the others
    bool cursor = true;             // show the mouse pointer when it's fullscreen, or has game_keys
    bool game_keys = false;         // get Event::PRESS and RELEASE too, to know what's being held down
    // Of the title while the window is in use. The brand kit has this bronze for that and nothing else.
    uint32_t title = 0xD3AC69, title_text = 0x15201D, shadow = 0x041C19;
    int title_height = 37, radius = 8;
};
// Opens a window and draws in it from now on. w and h are the part inside the frame.
// Returns its number, or 0 if it can't.
int gfx_open(const char *title, int w, int h, const WindowStyle &style = {});
// Changes the one you're drawing in. After a change of size, draw everything again.
bool gfx_change(const char *title, int w, int h, const WindowStyle &style = {});
void gfx_select(int window);        // if you have several: the one to draw in
bool gfx_begin();                   // the whole screen, if you have no window yet
void gfx_end();                     // closes the one you're drawing in
bool gfx_active();
int gfx_width();                    // of what you're drawing in, or of the screen if that's nothing yet
int gfx_height();
int screen_width();
int screen_height();
// Draw in memory of your own instead: w * h colours, row by row. nullptr goes back.
void gfx_target(uint32_t *pixels, int w, int h);
void gfx_clip(int x, int y, int w, int h);
// radius is how round the corners are; 0 is square.
void gfx_rect(int x, int y, int w, int h, int radius, uint32_t color);
uint32_t gfx_get(int x, int y);
void gfx_line(int x0, int y0, int x1, int y1, uint32_t color);
void gfx_ellipse(int x, int y, int w, int h, uint32_t color, bool fill);
// The slope from the brand kit: a bar w wide that steps down to the right, for a title to stand on. The slope
// is gfx_step_width(h) wide, after w. radius is for the top left corner.
void gfx_step(int x, int y, int w, int h, int radius, uint32_t color);
int gfx_step_width(int h);
int gfx_step_edge(int row, int h);  // how far past w it reaches, this many pixels down
// In a desktop's dock: other windows show through here. Call it after drawing there.
void gfx_see_through(int x, int y, int w, int h);

// ---- the brand kit's icons and logos ----
// size is how tall. Icons are square, and 16 or more looks best. Logos are for 20 or more.
enum Symbol : char {
    SYMBOL_ALERT = 'a', SYMBOL_CHECK, SYMBOL_CLOSE, SYMBOL_DOWNLOAD, SYMBOL_FILE, SYMBOL_FOLDER, SYMBOL_IMAGE, SYMBOL_INFO,
    SYMBOL_MAXIMIZE, SYMBOL_MINIMIZE, SYMBOL_PERSON, SYMBOL_SEARCH, SYMBOL_SETTINGS, SYMBOL_TERMINAL, SYMBOL_WINDOW,
    SYMBOL_MARK = 'S', SYMBOL_SCUTOIDOS = 'O', SYMBOL_SCUTOID = 'C',
};
void gfx_symbol(int x, int y, Symbol symbol, int size, uint32_t color);
int gfx_symbol_width(Symbol symbol, int size);

// ---- pictures: PNG, JPEG, BMP, and the first frame of a GIF ----
// Names are files in the app's own folder, like "cat.png", or on the disk, like "/photos/cat.png".
// Without a size it's drawn as big as it is. With only a width, the height follows, and the other way
// round if w is -1. See-through parts work. False if there's no such picture.
// It's loaded the first time and then remembered, so call this as often as you like.
bool gfx_image(int x, int y, const char *name, int w = -1, int h = -1);
bool image_size(const char *name, int *w, int *h);

// To look after one yourself, such as to change its colours:
struct Image {
    int w, h;
    uint32_t *pixels;               // w * h of them, row by row: 0xAARRGGBB, where AA is 0 for see-through to 0xFF for solid
    bool smooth = true;             // false: keep hard edges when it's made bigger, for pixel art
    struct ImageSize *sizes = nullptr;      // for gfx_image: how it looks at the last few sizes it was drawn at
};
// nullptr if it can't, and then `problem` says why.
Image *load_image(const char *name, const char **problem = nullptr);
Image *decode_image(const void *data, size_t size, const char **problem = nullptr);     // a file that's in memory
void image_changed(Image *image);   // call this after changing its pixels
void free_image(Image *image);
void gfx_image(int x, int y, Image *image, int w = -1, int h = -1);
// The "icon" in an app's app.json, size * size big: gfx_icon(20, 30, "paint", 40).
// False if it has none, so you can draw something else there.
bool gfx_icon(int x, int y, const char *app, int size);
Image *app_icon(const char *app);   // the same, for ui_image(). nullptr if it has none. Don't change or free it
// Plain colours with nothing see-through: image_w * image_h of them, row by row, stretched to w * h.
void gfx_image(int x, int y, int w, int h, const uint32_t *image, int image_w, int image_h);
// x, y is the top left. A line is 16 * scale pixels tall. Letters have different
// widths, so to line things up, ask gfx_text_width() instead of counting letters.
void gfx_text(int x, int y, const char *s, size_t n, uint32_t color, int scale);
int gfx_text_width(const char *s, size_t n, int scale = 1);
// What gfx_text uses from now on: Golos Text for reading, its Medium for buttons, JetBrains Mono for commands and
// code, where every letter is as wide, or Hepta Slab for headings. size is in pixels, such as 18 for a heading.
// Without it, letters are 15 pixels in lines of 16.
enum Font : int { FONT_SANS, FONT_BOLD, FONT_MONO, FONT_DISPLAY, FONT_SYMBOLS };
void gfx_font(Font font, int size = 0);
int gfx_text_height(int scale = 1);     // of one line
void gfx_flush();
void gfx_cursor(bool visible);      // only matters in fullscreen

// ---- everyone's windows ----
// For docks and the like:  WindowInfo w = {}; while (next_window(&w)) print(w.title);
struct WindowInfo {
    int id;
    char title[64];
    uint32_t color;                 // of the title bar
    bool focused, minimized;
    bool terminal;                  // it has a prompt, or text from a program
};
bool next_window(WindowInfo *w);
void focus_window(int id);          // brings it to the front, and back if it was minimized
void minimize_window(int id);
void close_window(int id);          // like clicking its x
