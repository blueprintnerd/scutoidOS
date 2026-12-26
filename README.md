# scone

A small 64-bit microkernel OS. It boots with Limine into a terminal, and has a Python-like language built in
that can take input, print output, and draw on the screen.

## Running it

    .\run.ps1

This builds in WSL (needs `g++`, `make` and `git`) and boots in QEMU for Windows. The first build downloads Limine.
Click the QEMU window to give scone the mouse, and press Ctrl+Alt+G to get it back.

On a real UEFI PC: run `make` and copy what's inside `esp/` to a FAT32 USB stick. This is
untested. Secure Boot has to be off, and the keyboard must be PS/2 (most laptops' built-in ones are), as there's
no USB driver.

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

- Drag a window by its title bar. The `-` hides it and the `x` closes it. If a program is stuck, click `x` twice.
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
    "color": "#E05561"
}
```

| Setting       | What it does                                                                                  |
|---------------|-----------------------------------------------------------------------------------------------|
| `language`    | `"python"` or `"c++"`. The only one you need                                                  |
| `name`        | what people see, such as in the launcher. Without it, the folder's name                       |
| `description` | shown by the `apps` command                                                                   |
| `color`       | its circle in the launcher                                                                    |
| `main`        | Python only: the file it starts with, if that isn't `main.py`                                 |
| `launcher`    | `false` leaves it out of the launcher                                                         |
| `private`     | `true` means only other programs can open it: see below                                       |

Then run `.\run.ps1`. There's no list to update, and a mistake in `app.json` stops the build and says which line it's on.

- **Python:** `import levels` and `from enemies.boss import Boss` find the app's own files. Modules that every app can use,
  such as `qt`, are in `user/lib/`.
- **C++:** every `.cpp` in the folder becomes one program, and it starts at `main()`. `#include "enemies/boss.h"` works from
  anywhere in the app. The folder's name can be up to 15 letters.
- **Other files** are built into the app. Read them with `app_file("maps/first.txt")`, which is in `scone.h` for C++ and in
  the `scone` module for Python. They can't change while scone runs; for things that do, see Files below.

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

There's no C or C++ standard library, so no `printf`, `std::string` or `new`: use `kprintf`, `kmalloc` and `kfree`.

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

1. **Ready made:** `ui_label`, `ui_button`, `ui_checkbox`, `ui_slider`, `ui_input`, with `ui_row` for side by side.
2. **Restyled:** change colours, sizes and corner `radius` in `theme`, or set `theme.draw_button` to your own function.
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
`.dock = 32` keeps its bottom 32 pixels in front of them.

If a program crashes, scone prints the address (`rip`). To find the line, run
`addr2line -e user/bin/NAME ADDRESS` in WSL.

### Files

Files live on a FAT32 disk, in `disk.img`. The first build makes it (128 MB), and later builds and `make clean` leave it
alone. Delete it to start again with an empty one. At the prompt: `ls`, `cat`, `write`, `mkdir`, `cp`, `mv` and `rm`.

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
(`user/servers/disk.cpp`), which drives the SATA controller. scone only uses a disk whose label is `SCONE`, so on a real
computer it leaves your other disks alone.

### Fonts

`gfx_text` uses Roboto. `gfx_font(FONT_BOLD)` and `gfx_font(FONT_MONO)` switch to Roboto Medium and Roboto Mono, and
`gfx_font(FONT_SANS)` switches back. The size is a multiple of 16 pixels. Letters have different widths, so use
`gfx_text_width` to centre or line up text. In Python they're `fb.font(fb.FONT_BOLD)` and `fb.text_width("hello")`.

To use a different font, replace a `.ttf` in `user/fonts/` and rebuild. The terminal needs one where every letter is as
wide. For letters at any size, `user/lib/fonts.h` gives you the pixels of each one.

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
fb.clear(0x000040)
fb.rect(100, 100, 200, 80, 0xE05561)        # x, y, width, height
fb.rect(100, 200, 200, 80, 0x4AA5F0, 12)    # the same with round corners: the 12 is the radius
fb.circle(400, 300, 50, 0x8CC265)           # centre, radius
fb.line(0, 0, 639, 479, 0xFFFFFF)
fb.text(110, 130, "hello", 0xFFFFFF, 2)     # the 2 is the size
fb.flush()
while True:
    event = fb.event(1)                     # wait up to a second
    if event and event[0] in ("key", "close"):      # ("key", name), ("mouse", x, y, buttons) or ("close",)
        break
```

Also: `width() height() pixel(x, y, c) get(x, y) frame(x, y, w, h, c) ellipse(x, y, w, h, c) clip(x, y, w, h)
cursor(True) mouse() close() screen_width() screen_height()`. With several windows, `fb.window` returns a number,
`fb.select(number)` picks which one to draw in, and `fb.event_window()` says which one the last event was for.

### qt: not really Qt

`user/lib/qt.py` imitates a little of PyQt on top of `fb`, and is written in scone's own Python.
It has QApplication, QWidget, QLabel, QPushButton, QLineEdit, QCheckBox, QVBoxLayout, QHBoxLayout, QTimer,
QPainter and QColor, with `signal.connect(function)`.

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
- Windows use [Roboto](https://github.com/googlefonts/roboto-2) (Apache 2.0) and the terminal uses
  [Roboto Mono](https://github.com/googlefonts/RobotoMono) (SIL Open Font License). The files in `user/fonts/` are cut
  down to the English letters, numbers and symbols. Their licences are next to them.
- Letters are drawn with [stb_truetype](https://github.com/nothings/stb) by Sean Barrett (public domain).
- The kernel's crash screen uses [Spleen](https://github.com/fcambus/spleen) by Frederic Cambus (BSD 2-Clause, licence
  in `kernel/src/font.h`), as the kernel has no business drawing smooth fonts.
