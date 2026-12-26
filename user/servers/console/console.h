#pragma once
#include "fonts.h"
#include "scone.h"
#include "sys.h"

// The console server: main.cpp takes messages and keeps track of programs,
// terminal.cpp is the text, and windows.cpp puts everything on the screen.
//
// It never waits for anyone: it only replies and notifies. That way no program
// or driver can freeze it.

struct Box { int x, y, w, h; };

// Events waiting to be read.
struct Queue {
    static constexpr unsigned SIZE = 128;
    Event events[SIZE];
    unsigned head, tail;
    bool empty() const { return head == tail; }
    void push(const Event &e);
};

struct Terminal;

// A program that has talked to us, or that one of those started.
struct Client {
    int pid;                    // 0: unused
    int starter;                // who takes over the terminal when it ends
    Terminal *terminal;
    Queue events;               // for its windows
    bool reading, terminal_only;
    uint64_t deadline;          // when to stop waiting for an event
};
constexpr int MAX_CLIENTS = 64;
extern Client clients[MAX_CLIENTS];
Client *find_client(int pid);           // null if we've never heard of it
Client *client_of(int pid);             // the same, but starts keeping track of it. Null if it has ended
bool has_window(const Client *c);

// ---- windows.cpp ----

struct Window {
    int id;                     // 0: unused
    int owner;                  // pid, or 0 for a terminal
    Terminal *terminal;
    WindowSpec spec;            // as last asked for
    int x, y, w, h;             // where it really is. The part inside the frame
    uint32_t *pixels;           // what's in it; null until it's first drawn
    uint32_t *next;             // after a change of size, until that's drawn
    int next_w, next_h;
    bool minimized;
    bool framed() const { return !(spec.flags & (WINDOW_FULLSCREEN | WINDOW_DESKTOP)); }
};

extern int width, height;       // of the screen. 0: there isn't one
extern Window *focused;

void windows_start();
int64_t window_open(Client *c, int wanted, const WindowSpec &spec, int64_t *memory);
int64_t window_change(int pid, int id, const WindowSpec &spec, int64_t *memory);
int64_t window_flush(int pid, int id, Box changed);
void window_close(Window *w);
void windows_close_all(int pid);
Window *find_window(int id);
Window *next_window_after(int id);
void window_action(Window *w, int64_t action);
void focus(Window *w);
void switch_window();
void show_unshown(int pid);     // windows that were never drawn in, once their program waits for input
Window *open_terminal_window(Terminal *t, int w, int h, bool in_front);
void damage(const Window *w, Box part);         // part of the inside of a window needs drawing again
void mouse_moved(int dx, int dy, int buttons);
void mouse_where(int id, int64_t *x, int64_t *y);
bool update_screen();           // false if there was nothing to do
bool screen_changed();

// ---- terminal.cpp ----

struct Terminal {
    bool used;
    int cols, rows, scale;
    // A cell is: character | colour << 8 | inverted << 12.
    uint16_t *cells, *shown;
    int cx, cy;
    uint16_t color;
    int esc_state, esc_args[4], esc_count;
    bool dirty;

    Window *window;             // null until there's something to see
    char title[64];
    Queue keys;
    int foreground;             // gets what's typed, and Ctrl+C
    bool by_default;            // nobody said so: it was just the first to ask
    int leader;                 // the first program in it, which Ctrl+backslash leaves alone
    bool closes_itself;         // when its programs have ended
    bool ended;                 // they have; waiting for a key
};
constexpr int MAX_TERMINALS = 24;
extern Terminal terminals[MAX_TERMINALS];
extern Terminal *const main_terminal;           // fills the screen, and is on the serial port too

void terminals_start();
Terminal *terminal_open(const char *title);
void terminal_write(Terminal *t, const char *s, int n);
void terminal_show(Terminal *t);
void terminal_key(Terminal *t, int key);
void terminal_close(Terminal *t);               // and end what's running in it
void terminal_check(Terminal *t);               // after a program in it ended
bool terminals_draw();                          // text that changed -> pixels
void terminal_redraw(Terminal *t);              // all of it
void serial_add(char c);
