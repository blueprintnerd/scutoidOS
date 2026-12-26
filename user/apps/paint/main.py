# Draw with the mouse, using the framebuffer directly.
import fb

COLORS = [0xFFFFFF, 0xE05561, 0x8CC265, 0x4AA5F0, 0xE5C07B, 0xC162DE, 0x11131A]
BAR = 40

fb.window("Draw", 800, 560)
color = COLORS[0]
size = 3
fb.clear(COLORS[-1])


def draw_bar():
    fb.rect(0, 0, fb.width(), BAR, 0x2A2F3A)
    for i, c in enumerate(COLORS):
        fb.rect(8 + i * 36, 6, 28, 28, 0xFFFFFF if c == color else 0x6B717D, 6)
        fb.rect(9 + i * 36, 7, 26, 26, c, 5)
    fb.text(280, 12, f"size {size} (up/down)   c: clear   esc: quit", 0xD7DAE0)


draw_bar()
fb.flush()
last = None
while True:
    event = fb.event(1)
    if not event:
        continue
    if event[0] == "close":
        break
    if event[0] == "key":
        key = event[1]
        if key == "esc":
            break
        elif key == "up":
            size = min(30, size + 1)
        elif key == "down":
            size = max(1, size - 1)
        elif key == "c":
            fb.clear(COLORS[-1])
        draw_bar()
        fb.flush()
        continue
    x, y, buttons = event[1:]
    if not buttons & 1:
        last = None
        continue
    if y < BAR and last is None:
        i = (x - 8) // 36
        if 0 <= i < len(COLORS):
            color = COLORS[i]
            draw_bar()
            fb.flush()
        continue
    if last is None:
        last = (x, y)
    # Fill in the gap since the last event with a row of dots.
    steps = max(abs(x - last[0]), abs(y - last[1]), 1)
    fb.clip(0, BAR, fb.width(), fb.height() - BAR)
    for i in range(0, steps + 1, max(1, size // 2)):
        fb.circle(last[0] + (x - last[0]) * i // steps, last[1] + (y - last[1]) * i // steps, size, color)
    fb.circle(x, y, size, color)
    fb.clip()
    last = (x, y)
    fb.flush()
fb.close()
