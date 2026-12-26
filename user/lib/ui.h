#pragma once
#include "scone.h"

// Windows and buttons for C++ programs. There are no objects to set up or
// callbacks: you own the loop, and each time round you say what's in the window.
//
//     Window w = {.title = "Hi"};
//     int count = 0;
//     while (ui_frame(&w)) {
//         ui_label("Clicked %d times", count);
//         if (ui_button("Click me")) count++;
//     }
//
// Go as low as you like: change `theme`, replace how buttons are drawn, put things
// at exact positions, or take a box and draw in it with the gfx_ functions.

struct Box { int x, y, w, h; };     // in pixels, from the top left of the window

struct Window {
    const char *title = "scone";
    int width = 320;
    int height = 0;             // 0: as tall as what's in it
    int x = -1, y = -1;         // on the screen. -1: wherever there's room
    bool fullscreen = false;    // the whole screen, with no title bar
    bool desktop = false;       // the same, but behind every other window
    int dock = 0;               // for a desktop: the bottom this many pixels stay in front of the others
    bool esc_closes = true;
};

// Colours are 0xRRGGBB, sizes are pixels. Change any of it at any time, even
// halfway through a frame to make one thing look different.
enum ButtonState { UI_HOVER = 1, UI_DOWN = 2, UI_FOCUS = 4 };
struct Theme {
    uint32_t window = 0xECEFF4, shadow = 0x101820;
    uint32_t title = 0x3B6EA5, title_text = 0xFFFFFF;
    uint32_t text = 0x20242C, faint = 0x8A93A0;
    uint32_t button = 0xFFFFFF, button_hover = 0xE3ECF7, button_down = 0xC5D3E6, button_text = 0x20242C;
    uint32_t border = 0x9AA5B4, accent = 0x3B6EA5;
    int padding = 12, spacing = 8, row_height = 30, title_height = 26;
    int radius = 6, window_radius = 8;      // how round the corners are; 0 is square
    int text_scale = 1;         // 2 is double size
    // Draws a button instead of the usual way. state is a mix of ButtonState.
    void (*draw_button)(Box box, const char *text, int state) = nullptr;
};
extern Theme theme;

// ---- the loop ----
// Shows what you drew, waits for something to happen, and starts again.
// False once the window is closed.
bool ui_frame(Window *w);
void ui_close();
// Come round again after this long even if nothing happens. Call it every frame.
void ui_animate(int ms);

// ---- things to put in a window, from top to bottom ----
[[gnu::format(printf, 1, 2)]] void ui_label(const char *fmt, ...);
bool ui_button(const char *text);                       // true when clicked
bool ui_checkbox(const char *text, bool *on);           // true when changed
bool ui_slider(int *value, int min, int max);           // true when changed
bool ui_input(char *text, size_t size, const char *hint = "");  // true on Enter

// ---- layout ----
void ui_row(int count);                     // the next `count` things go side by side
void ui_space(int pixels);
void ui_place(int x, int y, int w, int h);  // the next thing goes exactly here in the window
Box ui_box(int height);                     // take some room to draw in yourself

// ---- doing it yourself ----
bool ui_hover(Box b);           // is the mouse over it?
bool ui_clicked(Box b);         // was it clicked just now?
bool ui_held(Box b);            // is the left button down over it?
int ui_key();                   // the key just pressed, or 0
void ui_text(int x, int y, const char *s, uint32_t color, int scale = 1);
void ui_text_centered(Box b, const char *s, uint32_t color, int scale = 1);