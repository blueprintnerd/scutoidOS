# scone

A small 64-bit microkernel OS. It boots with Limine into a terminal, and has a Python-like language built in
that can take input, print output, and draw on the screen.

## Running it

    .\run.ps1

This builds in WSL (needs `g++`, `make` and `git`) and boots in QEMU for Windows. The first build downloads Limine.
Click the QEMU window to give scone the mouse. It stays inside the window until you press Ctrl+Alt+G.

`run.ps1` lets scone run directly on your processor if Windows allows it, which makes it many times faster. If QEMU says
it can't use `whpx`, turn on "Windows Hypervisor Platform" in "Turn Windows features on or off".

It also makes `scone.iso`, which has the whole OS in one file. Open it as a CD in VirtualBox, VMware or another virtual
machine, or write it to a USB stick to start a real PC. In Rufus, pick "DD Image" when it asks. Writing it erases the
stick. It starts on both UEFI and older BIOS PCs.

Your files aren't in the ISO, as they're in `disk.img`. To keep files when you start from the ISO, attach an empty
virtual hard disk (SATA or IDE, at least 40 MB), start scone and type `format`. You only do that once. `format` refuses
any disk that isn't empty, so it can't erase your other ones.

Real PCs are untested. Secure Boot has to be off, and the keyboard must be PS/2 (most laptops' built-in ones are), as
there's no USB driver. `make iso` in WSL makes the ISO without running anything.

## How it fits together

The kernel (`kernel/`) only does memory, processes, scheduling, and passing messages between processes. Everything
else is an ordinary program in `user/`, with its own memory and no access to the hardware beyond what it's given:

| Program   | Job                                                                      | Allowed to use          |
|-----------|--------------------------------------------------------------------------|-------------------------|
| `init`    | starts the others, restarts them if they crash, tells programs where they are | reset and power ports |
| `console` | windows, terminals, the mouse pointer, and who gets which key            | the framebuffer, and ending programs that are stuck |
| `ps2`     | keyboard and mouse driver                                                | its ports, IRQs 1 and 12 |
| `serial`  | serial port driver                                                       | its ports, IRQ 4        |
| `shell`   | the prompt; runs each command as a new process                           | nothing                 |
| `python`  | the language; one process per program                                    | nothing                 |

Printing sends a message to `console`. A key press goes from the kernel (as a notification) to `ps2`, then to
`console`, then to the program whose window you're using. Each window is a picture in memory shared with `console`, which
stacks them up and draws the frames.

`shared/abi.h` lists every system call and message. Two rules keep it from locking up: `console` and `init` never
wait for another program, and the kernel never waits for anything.

Try `ps`, `crash` and `restart ps2`. Ctrl+C asks a program to stop, and `Ctrl+\` kills it.

## Windows and running several things at once

`launcher` is the desktop. It stays behind everything, and its dock shows what's open. Without it, windows float over
the terminal you started in.

- Drag a window by its title. The `-` hides it and the `x` closes it. If a program is stuck, click `x` twice.
- Ctrl+Tab (or Alt+Tab, if Windows doesn't take it first) goes to the next window.
- `paint &` starts something without waiting for it, so you can keep typing.
- `terminal` opens another terminal, and `terminal guess` runs something in one. `exit` or Ctrl+D closes it.
- `windows` lists what's open.

A program started from a window gets a terminal of its own if it prints or asks for something. It stays open afterwards
until you press a key. The serial port is always the first terminal, whatever is on the screen.

To add a server: put its source in `user/servers/`, add it to `SYSTEM` in `user/GNUmakefile`, list it in
`limine.conf`, and add it to the table in `user/servers/init.cpp`.

## Making an app

An app is a folder in `user/apps/`. The folder's name is what you type to start it.

```
user/apps/mygame/
    app.json            what it is
    main.py             where it starts (main.cpp in C++)
    icon.png            its icon, if you want one
    levels.py           as many more files as you like
    enemies/boss.py     in folders too
    maps/first.txt      any other files it needs
```

`app.json` describes it:

```json
{
    "name": "My Game",
    "description": "Jump over things",
    "language": "python",
    "color": "#0F766E",
    "icon": "icon.png"
}
```

| Setting       | What it does                                                                                  |
|---------------|-----------------------------------------------------------------------------------------------|
| `language`    | `"python"`, `"c++"` or `"c"`. The only one you need                                           |
| `name`        | what people see, such as in the launcher. Without it, the folder's name                       |
| `description` | shown by the `apps` command                                                                   |
| `icon`        | a picture in the app's folder, for the launcher: PNG, JPEG, BMP or GIF. See below             |
| `color`       | the square behind its first letter in the launcher, if it has no icon                         |
| `main`        | Python only: the file it starts with, if that isn't `main.py`                                 |
| `flags`       | C and C++ only: more options for the compiler, such as `"-DLEVELS=5"`                         |
| `launcher`    | `false` leaves it out of the launcher                                                         |
| `private`     | `true` means only other programs can open it: see below                                       |

Then run `.\run.ps1`. There's no list to update.

If an app has a mistake in it, such as in its `app.json` or its C++, that app is left out and everything else works as usual. The
end of the build says which and why, and so does scone when it starts and when you type the app's name.

- **Python:** `import levels` and `from enemies.boss import Boss` find the app's own files. Modules that every app can use,
  such as `qt`, are in `user/lib/`.
- **C and C++:** every `.cpp` and `.c` in the folder becomes one program, and it starts at `main()`. `#include "enemies/boss.h"` works from
  anywhere in the app. The folder's name can be up to 15 letters.
- **Other files** are built into the app. Read them with `app_file("maps/first.txt")`, which is in `scone.h` for C++ and in
  the `scone` module for Python. They can't change while scone runs; for things that do, see Files below.

### Icons

Put a picture in the app's folder and its name in `app.json`: `"icon": "icon.png"`, or `"icon": "art/icon.png"` if it's in a
folder there. Any size works, as the build makes big ones smaller (128 x 128). Square ones look best, and see-through parts
stay see-through.

To show an app's icon in a program of your own, use its folder's name. It's false if that app has no icon:

```cpp
if (!gfx_icon(20, 30, "paint", 40)) gfx_rect(20, 30, 40, 40, 8, 0x0B3B36);    // 40 x 40
if (Image *icon = app_icon("paint")) ui_image(icon, 40);                            // in a window, like other widgets
```

In Python that's `fb.icon(20, 30, "paint", 40)`.

### Help pages

Put text files in a `help` folder inside an app, and they become pages that a help app can show. The first line is the title,
and the rest is the page.

For example, `user/apps/mygame/help/1-start.txt`:

```
How to play
Use the arrow keys to move, and space to jump.
```

They can be `.txt` or `.md`, and an app's pages are in order of file name. Nothing changes the text on the way: a line stays
one line however long it is, and what `##` or `*` means is up to the help app.

To show them, go through `help_pages` in C++:

```cpp
for (const HelpPage &page : help_pages) kprintf("%s: %s\n%s\n", page.app->name, page.title, page.text);
```

or `list_help()` in Python:

```python
from scone import list_help
for page in list_help():
    print(page["app"], page["app_name"], page["title"], page["text"])
```

`help` is already a command, so the help app's folder needs another name, such as `guide`. Its `"name"` can still be
`"Help"`. Pages that aren't about one app can go in its own `help` folder. To open it at your app's page, use
`launch("guide mygame")`: in the help app, that's `argv[1]` in C++ and `scone.argv[1]` in Python.

### Finding the other apps

`installed_apps` in `scone.h` lists every app, as the launcher does. In Python that's `scone.list_apps()`.

For a tool that's only one function, there's also `user/commands/`: see "Small commands in C++".

## Apps in C++

Your program has an ordinary `main(argc, argv)`. `user/lib/scone.h` lists everything you can call, and
`user/apps/componentmall/` shows what can go in a window.

There's no C++ standard library, so no `std::string` or `new`. Most of the C one is there: see below.

### C

`user/libc/` has the everyday parts of the C library, for apps in C and for getting existing C programs to run: `stdio.h`,
`stdlib.h`, `string.h`, `ctype.h`, `math.h`, `time.h` and a few more. `fopen` looks in the app's own folder first, then on
the disk. From C++ you can mix it with `scone.h`, which C can't include, so a C program needs one small `.cpp` file to open a
window. `user/apps/doom/main.cpp` is that file for DOOM.

### Games

- With `WindowStyle.game_keys` on, `next_event` also gives you `Event::PRESS` and `Event::RELEASE`, so you know what's being
  held down. That includes `KEY_SHIFT`, `KEY_CTRL` and `KEY_ALT`. If your window loses the keyboard, held keys are released.
- `gfx_image` can also draw plain colours from memory, stretched to the size you want, for a game that makes each frame itself.

### DOOM

`user/apps/doom/` is [doomgeneric](https://github.com/ozkl/doomgeneric), under the GPL (see `doomgeneric/LICENSE` there), with
the free first episode, `doom1.wad`. If you own the full game, put its `doom.wad` or `doom2.wad` in the same folder and
rebuild. Git ignores those, as they aren't free, but `scone.iso` will have them in it, so don't share it then. The controls are in `help/controls.txt`, and saved games go in `/doom` on the
disk. There's no sound, as scone has no sound driver.

### Private apps

With `"private": true` in its `app.json`, an app is left out of the launcher, `apps` and Tab, and can't be typed at the
prompt. Another program opens it with `run_program` or `start_program`, not `run` or `launch`. To let only one program
do that, check who it was:

```cpp
if (!started_by("launcher")) { print("Open me from the launcher.\n"); return 1; }
```

This works in Python too, with `from scone import *`.

### Windows in C++

`user/lib/ui.h` gives you windows without taking over: you own the loop, and each time round you say what's in it.

```cpp
#include "ui.h"

int main(int, char **) {
    Window w = {.title = "Hi"};
    int count = 0;
    while (ui_frame(&w)) {
        ui_label("Clicked %d times", count);
        if (ui_button("Click me")) count++;
        if (ui_button("Paint")) launch("paint");
    }
    return 0;
}
```

Use whichever level you need, and mix them freely:

1. **Ready made:** `ui_heading`, `ui_label`, `ui_button`, `ui_primary_button`, `ui_danger_button`, `ui_checkbox`, `ui_switch`,
   `ui_slider`, `ui_input`, `ui_image`, with `ui_row` for side by side.
2. **Restyled:** change colours, sizes and corner `radius` in `theme`, start from `theme = dark_theme()`, or set `theme.draw_button`
   to your own function.
3. **Your own:** `ui_box` gives you room in the window to draw in with `gfx_...`, and `ui_clicked` and `ui_hover` tell you
   about the mouse. `ui_place` puts something at an exact spot, and `.fullscreen = true` gives you the whole screen.
   Positions are inside the window, wherever it is on the screen.
4. **No help at all:** skip `ui.h` and use `gfx_open(title, width, height)` for a window, or `gfx_begin()` for the whole
   screen, and `next_event`. An event of type `Event::CLOSE` means the `x` was clicked.
5. **Messages:** `user/lib/sys.h` has the system calls themselves, as the drivers in `user/servers/` use them.

`user/apps/launcher/` shows levels 1 to 3.

`launch("paint")` starts something and carries on. `run("paint")` waits until it ends, and your window doesn't answer
while it does. For a dock of your own, `next_window` goes through the open windows, and `focus_window`,
`minimize_window` and `close_window` do what they say. `.desktop = true` puts your window behind all the others, and
`.dock = 32` keeps its bottom 32 pixels in front of them. `gfx_see_through` lets windows show through part of that.

If a program crashes, scone prints the address (`rip`). To find the line, run
`addr2line -e user/bin/NAME ADDRESS` in WSL.

### Files

Files live on a FAT32 disk, in `disk.img`. The first build makes it (128 MB), and later builds and `make clean` leave it
alone. Delete it to start again with an empty one. At the prompt: `ls`, `cat`, `write`, `mkdir`, `cp`, `mv`, `rm` and
`format`, which sets up an empty disk.

```cpp
save_file("/notes.txt", "hello", 5);
size_t size;
if (char *text = load_file("/notes.txt", &size)) { print(text); kfree(text); }

FileInfo f = {};
while (next_file("/", &f)) kprintf("%s: %lu bytes\n", f.name, f.size);
```

`user/lib/scone.h` has the rest. A negative result is an error, and `error_text(result)` puts it in words. There's no
current folder, so paths start from the top. In Python, `from scone import *` gives `load_file`, `save_file(path, text)`,
`append_file`, `list_files`, `file_exists`, `delete_file`, `move_file` and `make_folder`, which raise OSError.

A program sends a message to `fat32` (`user/servers/fat32/`), which understands the format. It asks `disk`
(`user/servers/disk.cpp`), which drives SATA and older IDE disks. scone only uses a disk whose label is `SCONE`, so on a
real computer it leaves your other disks alone. `disk_info` and `format_disk` do what `format` does.

### Pictures

PNG, JPEG, BMP and GIF (its first frame) all work, with see-through parts. Put the file in your app's folder and use its name:

```cpp
ui_image("cat.png");                        // in a window, from the top down like everything else
ui_image("cat.png", 64);                    // 64 pixels tall
if (ui_clicked(ui_image("cat.png"))) ...    // as a button
gfx_image(20, 30, "cat.png");               // at an exact spot
gfx_image(20, 30, "cat.png", 200);          // 200 wide, with the height to match
```

In Python:

```python
fb.image(20, 30, "cat.png")                 # x, y, name, and a width and height if you like
fb.image_size("cat.png")                    # (640, 480)
label.setPixmap(QPixmap("cat.png").scaledToWidth(200))      # with qt
```

- A name that starts with `/`, such as `"/photos/cat.png"`, is on the disk instead. If that file changes, so does the picture.
- The names have no spaces, like those of all of an app's files.
- They're loaded once and remembered, so drawing one every frame is fine.
- `ui_image` shows what's wrong in red if it can't load the picture. In Python it's an OSError, and `gfx_image` returns false.
- `load_image` gives you the pixels, to look at or change. Set `smooth = false` on it to make pixel art bigger with hard edges.

### Fonts

`gfx_text` uses Golos Text. `gfx_font(FONT_BOLD)` switches to its Medium, for buttons, `gfx_font(FONT_MONO)` to JetBrains
Mono, for commands and code, and `gfx_font(FONT_DISPLAY, 18)` to Hepta Slab 18 pixels tall, for headings.
`gfx_font(FONT_SANS)` switches back. Letters have different widths, so use `gfx_text_width` to centre or line up text. In
Python they're `fb.font(fb.FONT_DISPLAY, 18)` and `fb.text_width("hello")`.

To use a different font, replace a `.ttf` in `user/fonts/` and rebuild. The terminal needs one where every letter is as
wide. For letters at any size, `user/lib/fonts.h` gives you the pixels of each one.

### The brand kit

Everything starts out in the Scutoid brand kit's light theme, so a program that leaves the colours alone matches the rest.

- The colours are in `Theme` in `user/lib/ui.h`, with the same names in `user/lib/qt.py`.
- **Bronze** is only for the window in use: `console` draws the frames, and every other window's title is grey.
- `gfx_step` draws the slope that a title stands on.
- `gfx_symbol(20, 30, SYMBOL_FOLDER, 16, theme.text)` draws one of the kit's icons, and `SYMBOL_MARK` and `SYMBOL_SCUTOIDOS`
  are the logos. In Python: `fb.symbol(20, 30, "folder", 16, 0x15201D)`, `"mark"` and `"scutoidOS"`.
- `user/apps/launcher/wallpaper.png` is the terrain of version 1.0. For the next version, save the picture that the kit's
  `Scutoid.terrain('1.1', {width: 1600, height: 1000, size: 215, highlight: false})` makes over it.

## Small commands in C++

Make a new file in `user/commands/`, such as `greet.cpp`, and rebuild. There's no list to update.

```cpp
#include "shell.h"

COMMAND(hello, "say hello to someone") {
    kprintf("Hello, %s!\n", argc > 1 ? argv[1] : "world");
}
```

## The Python

Works: functions, closures, classes with single inheritance, exceptions, comprehensions, lambdas, decorators,
f-strings, slices, and lists, dicts, sets and tuples.

Different from real Python:

- Integers are 64-bit. Going past that raises OverflowError.
- No `yield`, `with`, `async`, `:=`, `eval` or `open`. Classes can't inherit from built-in types like `list`.
- `map`, `zip`, `dict.keys()` and so on return lists.
- Strings are ASCII. Other characters count as several and show as `?`.
- Objects that refer to each other in a loop aren't freed until the program ends.
- `time.time()` counts from boot.

Modules: `math`, `random`, `time`, `scone`, `fb`, `qt`.

`scone.run("command")` runs a terminal command, `scone.launch("command")` does without waiting for it, and `scone.argv` holds a script's arguments.

### C-style extras

Ordinary Python still works as usual. On top of it, variables and functions can have types, as in C++:

```python
int x = 7 / 2                   # 3
float speed = 2                 # 2.0
char c = 'A'
c = c + 1                       # 'B'
print(c - 'A')                  # 1
char name[64] = "Bob"           # text, up to 63 characters when it's set
int scores[5]                   # a list: [0, 0, 0, 0, 0]

int add(int a, int b = 1):      # the type replaces def; still a colon and indentation
    return a + b
```

- The types are `int`, `float` (or `double`), `bool`, `char` and `str`. A function can also be `void`.
- The type sticks: `x = 2.9` stores 2, and `x = "hi"` raises TypeError. Text isn't turned into a number by itself, so
  write `int age = int(input())`.
- Elements put in a list later aren't checked, and neither are attributes of a class (`self.x`).
- There are no pointers, braces or `x++` (use `x += 1`).

`from scone import *` gives the functions in `user/lib/scone.h` under the same names: `kprintf`, `readline`, `read_key`,
`next_event`, `sleep_ms`, `uptime_ms`, `run_program`, `mouse_position`, `gfx_begin`, `gfx_rect`, `gfx_text` and the rest.
`user/apps/example/` uses a lot of them. `readline` returns the text, or None on Ctrl+C.
`gfx_rect` takes the radius before the colour, as in C++; `fb.rect` takes it last, and you can leave it out.
`kmalloc` and `kfree` aren't there, as memory looks after itself.

### fb: the framebuffer

`fb.window("Title", 640, 480)` opens a window to draw in. Without that, you get the whole screen. Drawing goes to a hidden
buffer until `fb.flush()`. Colours are `0xRRGGBB`.

```python
import fb
fb.window("Shapes", 640, 480)
fb.clear(0xFFFFFF)
fb.rect(100, 100, 200, 80, 0x0F766E)        # x, y, width, height
fb.rect(100, 200, 200, 80, 0x0B3B36, 8)     # the same with round corners: the 8 is the radius
fb.circle(400, 300, 50, 0x64756F)           # centre, radius
fb.line(0, 0, 639, 479, 0x15201D)
fb.text(110, 130, "hello", 0xFFFFFF, 2)     # the 2 is the size
fb.flush()
while True:
    event = fb.event(1)                     # wait up to a second
    if event and event[0] in ("key", "close"):      # ("key", name), ("mouse", x, y, buttons) or ("close",)
        break
```

Also: `width() height() pixel(x, y, c) get(x, y) frame(x, y, w, h, c) ellipse(x, y, w, h, c) clip(x, y, w, h)
image(x, y, name) icon(x, y, app, size) cursor(True) mouse() close() screen_width() screen_height()`. With several windows, `fb.window` returns a number,
`fb.select(number)` picks which one to draw in, and `fb.event_window()` says which one the last event was for.

### qt: not really Qt

`user/lib/qt.py` imitates a little of PyQt on top of `fb`, and is written in scone's own Python.
It has QApplication, QWidget, QLabel, QPushButton, QLineEdit, QCheckBox, QVBoxLayout, QHBoxLayout, QTimer,
QPixmap, QPainter and QColor, with `signal.connect(function)`.

```python
from qt import *
app = QApplication([])
window = QWidget()
layout = QVBoxLayout(window)
label = QLabel("Not clicked yet")
button = QPushButton("Click me")
button.clicked.connect(lambda: label.setText("Clicked!"))
layout.addWidget(label)
layout.addWidget(button)
window.show()
app.exec()
```

## Tests

`make test` runs the language on Linux and compares its output with real Python's. It also does thousands of random
things to a FAT32 disk and checks every result.

## Credits

- Boots with [Limine](https://github.com/limine-bootloader/limine).
- Windows use [Golos Text](https://github.com/googlefonts/golos-text) and [Hepta Slab](https://github.com/mjlagattuta/Hepta-Slab),
  and the terminal uses [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono), all under the SIL Open Font License.
  `ScutoidSymbols.ttf` is made from the icons and logos in the Scutoid brand kit. The files in `user/fonts/` are cut
  down to the English letters, numbers and symbols. Their licences are next to them.
- Letters are drawn with [stb_truetype](https://github.com/nothings/stb) by Sean Barrett (public domain).
- The kernel's crash screen uses [Spleen](https://github.com/fcambus/spleen) by Frederic Cambus (BSD 2-Clause, licence
  in `kernel/src/font.h`), as the kernel has no business drawing smooth fonts.
