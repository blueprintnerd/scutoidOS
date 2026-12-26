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
};

struct Event {
    enum Type {
        NONE, KEY, MOUSE,
        CLOSE,              // the x was clicked: tidy up, then gfx_end()
        WINDOWS,            // for a desktop: a window was opened, closed or renamed, or has the keyboard now
    } type;
    int key;                // KEY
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
size_t heap_total();
size_t heap_used();

// ---- files ----
// On the disk in disk.img. Paths look like "/photos/cat.png". These return a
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
const char *error_text(int64_t error);

// ---- apps ----
// Everything in user/apps/, from each one's app.json:
//     for (const AppInfo &app : installed_apps) print(app.name);
struct AppInfo {
    const char *id;                 // its folder's name, which is also what you type to start it
    const char *name, *description;
    uint32_t color;
    const char *python;             // where it starts, such as "paint/main.py", or "" if it's in C++
    bool launcher;                  // should a launcher show it?
    bool hidden;                    // "private": only other programs can open it
};
struct AppList {
    const AppInfo *first;
    int count;
    const AppInfo *begin() const { return first; }
    const AppInfo *end() const { return first + count; }
};
extern const AppList installed_apps;
const AppInfo *find_app(const char *id);        // null if there isn't one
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
    bool cursor = true;             // show the mouse pointer when it's fullscreen
    uint32_t title = 0x3B6EA5, title_text = 0xFFFFFF, shadow = 0x101820;
    int title_height = 26, radius = 8;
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
// x, y is the top left. A line is 16 * scale pixels tall. Letters have different
// widths, so to line things up, ask gfx_text_width() instead of counting letters.
void gfx_text(int x, int y, const char *s, size_t n, uint32_t color, int scale);
int gfx_text_width(const char *s, size_t n, int scale = 1);
// What gfx_text uses from now on: Roboto, Roboto Medium, or Roboto Mono, where
// every letter is as wide.
enum Font : int { FONT_SANS, FONT_BOLD, FONT_MONO };
void gfx_font(Font font);
void gfx_flush();
void gfx_cursor(bool visible);      // only matters in fullscreen

// ---- everyone's windows ----
// For docks and the like:  WindowInfo w = {}; while (next_window(&w)) print(w.title);
struct WindowInfo {
    int id;
    char title[64];
    uint32_t color;                 // of the title bar
    bool focused, minimized;
};
bool next_window(WindowInfo *w);
void focus_window(int id);          // brings it to the front, and back if it was minimized
void minimize_window(int id);
void close_window(int id);          // like clicking its x
