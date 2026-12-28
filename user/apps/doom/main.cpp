// What connects Doom to scone. The game itself is in doomgeneric/, unchanged from
// https://github.com/ozkl/doomgeneric. It asks for these DG_ functions.
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "scone.h"

// doomkeys.h has its own idea of what these are.
constexpr int F1 = KEY_F1, F12 = KEY_F12, HOME = KEY_HOME, END = KEY_END;
#include "doomgeneric/doomkeys.h"
#include "doomgeneric/doomgeneric.h"

extern "C" int key_strafeleft, key_straferight, key_use;

static WindowStyle style;
static char title[64] = "DOOM";

// Doom's picture is 320 x 200, but its pixels were taller than wide: it's meant to fill a 4:3 screen.
static void picture_size(int *w, int *h) {
    int most_w = style.fullscreen ? screen_width() : 640, most_h = style.fullscreen ? screen_height() : 480;
    *w = most_w * 3 < most_h * 4 ? most_w : most_h * 4 / 3;
    *h = *w * 3 / 4;
}

static void set_window() {
    int w, h;
    picture_size(&w, &h);
    if (!gfx_active()) {
        if (gfx_open(title, w, h, style)) return;
        print("DOOM needs a screen.\n");
        exit(1);
    }
    gfx_change(title, w, h, style);
    gfx_rect(0, 0, gfx_width(), gfx_height(), 0, 0);        // the bars at the sides in fullscreen
}

void DG_Init() {
    style.game_keys = true;
    style.cursor = false;
    set_window();
}

void DG_SetWindowTitle(const char *text) {
    snprintf(title, sizeof title, "%s", text);
    set_window();
}

void DG_DrawFrame() {
    int w, h;
    picture_size(&w, &h);
    gfx_image((gfx_width() - w) / 2, (gfx_height() - h) / 2, w, h, DG_ScreenBuffer, DOOMGENERIC_RESX, DOOMGENERIC_RESY);
    gfx_flush();
}

uint32_t DG_GetTicksMs() { return static_cast<uint32_t>(uptime_ms()); }
void DG_SleepMs(uint32_t ms) {
    sleep_ms(ms);
    interrupt_requested = false;        // Ctrl is fire, so Ctrl+C doesn't mean stop here
}

static unsigned char doom_key(int key) {
    if (key >= F1 && key < F1 + 10) return static_cast<unsigned char>(0x80 + 0x3B + key - F1);
    if (key == F1 + 10) return KEY_F11;
    if (key == F12) return KEY_F12;
    if (key == HOME) return 0x80 + 0x47;
    if (key == END) return 0x80 + 0x4F;
    switch (key) {
    case KEY_UP: return KEY_UPARROW;
    case KEY_DOWN: return KEY_DOWNARROW;
    case KEY_LEFT: return KEY_LEFTARROW;
    case KEY_RIGHT: return KEY_RIGHTARROW;
    case KEY_PAGEUP: return KEY_PGUP;
    case KEY_PAGEDOWN: return KEY_PGDN;
    case KEY_DELETE: return KEY_DEL;
    case KEY_CTRL: return KEY_FIRE;
    case KEY_SHIFT: return KEY_RSHIFT;
    case KEY_ALT: return KEY_RALT;
    case '\n': return KEY_ENTER;
    case '\b': return KEY_BACKSPACE;
    default: return key < 128 ? static_cast<unsigned char>(key) : 0;
    }
}

// The next key to go down or come up, if there is one.
int DG_GetKey(int *pressed, unsigned char *key) {
    static bool alt;
    for (;;) {
        Event e = next_event(0);
        if (e.type == Event::NONE) return 0;
        if (e.type == Event::CLOSE) exit(0);
        if (e.type != Event::PRESS && e.type != Event::RELEASE) continue;
        *pressed = e.type == Event::PRESS;
        if (e.key == KEY_ALT) alt = *pressed;
        if (e.key == '\n' && alt) {
            if (!*pressed) continue;
            style.fullscreen = !style.fullscreen;
            set_window();
            continue;
        }
        *key = doom_key(e.key);
        if (*key) return 1;
    }
}

int main(int argc, char **argv) {
    // It says a lot while it starts, which would open a terminal. Errors still get through.
    fclose(stdout);
    // Saved games go here, and it's a place for more WADs.
    make_folder("/doom");
    chdir("/doom");
    key_use = ' ';                      // not a special key, so it can be typed in the name of a saved game
    key_strafeleft = ',';
    key_straferight = '.';
    doomgeneric_Create(argc, argv);
    for (;;) doomgeneric_Tick();
}
