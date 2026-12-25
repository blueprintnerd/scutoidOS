# The same program as user/programs/hello.cpp, in scone's Python.
from scone import *


int half(int n):
    return n / 2                # an int function gives a whole number


void draw(int x, int y):
    str text = "Click to move the ball. Press any key to finish."
    gfx_rect(0, 0, gfx_width(), gfx_height(), 0, 0x1B2B3A)
    gfx_ellipse(x - 40, y - 40, 80, 80, 0xE5C07B, True)
    gfx_text(20, 20, text, len(text), 0xFFFFFF, 1)
    gfx_flush()


char name[64] = readline("What's your name? ") or "nobody"
char first = name[0]
kprintf("Hello, %s! Your name starts with %c, which is number %d.\n", name, first, first)

print("Press g for graphics, or any other key to finish.")
char key = read_key()
if key == 'g' and gfx_begin():
    gfx_cursor(True)
    int x = half(gfx_width()), y = half(gfx_height())
    while True:
        draw(x, y)
        e = next_event(1000)    # wait up to a second
        if e.type == Event.KEY:
            break
        if e.type == Event.MOUSE and e.buttons & 1:
            x = e.x
            y = e.y
    gfx_end()
