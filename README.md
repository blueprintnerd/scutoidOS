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
| `console` | the screen, terminal text, mouse pointer and input queue                 | the framebuffer         |
| `ps2`     | keyboard and mouse driver                                                | its ports, IRQs 1 and 12 |
| `serial`  | serial port driver                                                       | its ports, IRQ 4        |
| `shell`   | the prompt; runs each command as a new process                           | nothing                 |
| `python`  | the language; one process per program                                    | nothing                 |

Printing sends a message to `console`. A key press goes from the kernel (as a notification) to `ps2`, then to
`console`, then to whichever program is reading. Graphics are drawn in memory shared with `console`.

`shared/abi.h` lists every system call and message. Two rules keep it from locking up: `console` and `init` never
wait for another program, and the kernel never waits for anything.

Try `ps`, `crash` and `restart ps2`. Ctrl+C asks a program to stop, and `Ctrl+\` kills it.

To add a server: put its source in `user/servers/`, add it to `SYSTEM` in `user/GNUmakefile`, list it in
`limine.conf`, and add it to the table in `user/servers/init.cpp`.

## Writing programs

There are three ways. For all of them: add the file, run `.\run.ps1`, and type its name.

| What                 | Where                                                    | Good for                       |
|----------------------|----------------------------------------------------------|--------------------------------|
| Program in C++       | `user/programs/NAME.cpp`, or several files in `user/programs/NAME/` | anything big or fast |
| Small command in C++ | any file in `user/commands/`                             | one-function tools             |
| Program in Python    | `user/scripts/NAME.py`                                   | quick things                   |

## Programs in C++

`user/programs/hello.cpp` is a starter to copy. It has an ordinary `main(argc, argv)` and shows text input, output,
keys, the mouse and graphics. `user/lib/scone.h` lists everything you can call.

There's no C or C++ standard library, so no `printf`, `std::string` or `new`: use `kprintf`, `kmalloc` and `kfree`.
Names can be up to 15 letters.

### Private programs

To make a program that only one other program can open, check who started it:

```cpp
if (!started_by("launcher")) { print("Open me from the launcher.\n"); return 1; }
```

The opener uses `run_program`, not `run`. If the file's name starts with `_`, the program is also left out of `help` and
Tab, and can't be typed at the prompt.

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
        if (ui_button("Paint")) run("paint");
    }
    return 0;
}
```

Use whichever level you need, and mix them freely:

1. **Ready made:** `ui_label`, `ui_button`, `ui_checkbox`, `ui_slider`, `ui_input`, with `ui_row` for side by side.
2. **Restyled:** change colours, sizes and corner `radius` in `theme`, or set `theme.draw_button` to your own function.
3. **Your own:** `ui_box` gives you room in the window to draw in with `gfx_...`, and `ui_clicked` and `ui_hover` tell you
   about the mouse. `ui_place` puts something at an exact spot, and `.fullscreen = true` gives you the whole screen.
4. **No help at all:** skip `ui.h` and use `gfx_begin` and `next_event`, as `hello.cpp` does.
5. **Messages:** `user/lib/sys.h` has the system calls themselves, as the drivers in `user/servers/` use them.

`user/programs/launcher.cpp` shows levels 1 to 3.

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

Make a new file in `user/commands/`, such as `hello.cpp`, and rebuild. There's no list to update.

```cpp
#include "shell.h"

COMMAND(hello, "say hello to someone") {
    kprintf("Hello, %s!\n", argc > 1 ? argv[1] : "world");
}
```

## Programs in Python

Put `name.py` in `user/scripts/` and rebuild. Then type `name`. Other scripts can `import name` too.
Use a name that would work as a Python variable.

`guess`, `paint` and `qtdemo` are examples. `cat NAME` shows a script's source. `py` starts a prompt.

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

`scone.run("command")` runs a terminal command, and `scone.argv` holds a script's arguments.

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
`user/scripts/chello.py` is `hello.cpp` rewritten this way. `readline` returns the text, or None on Ctrl+C.
`gfx_rect` takes the radius before the colour, as in C++; `fb.rect` takes it last, and you can leave it out.
`kmalloc` and `kfree` aren't there, as memory looks after itself.

### fb: the framebuffer

Drawing goes to a hidden buffer until `fb.flush()`. Colours are `0xRRGGBB`.

```python
import fb
fb.clear(0x000040)
fb.rect(100, 100, 200, 80, 0xE05561)        # x, y, width, height
fb.rect(100, 200, 200, 80, 0x4AA5F0, 12)    # the same with round corners: the 12 is the radius
fb.circle(400, 300, 50, 0x8CC265)           # centre, radius
fb.line(0, 0, 639, 479, 0xFFFFFF)
fb.text(110, 130, "hello", 0xFFFFFF, 2)     # the 2 is the size
fb.flush()
while True:
    event = fb.event(1)                     # wait up to a second
    if event and event[0] == "key":         # ("key", name) or ("mouse", x, y, buttons)
        break
```

Also: `width() height() pixel(x, y, c) get(x, y) frame(x, y, w, h, c) ellipse(x, y, w, h, c) clip(x, y, w, h)
cursor(True) mouse() close()`.

### qt: not really Qt

`user/scripts/qt.py` imitates a little of PyQt on top of `fb`, and is written in scone's own Python.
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
