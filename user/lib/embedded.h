#pragma once
#include <stdint.h>

// Files built into a program: what's in an app's folder besides C++ code. The
// python program has those of every Python app, such as "paint/main.py", as well as
// the modules in user/lib/, such as "qt.py". tools/apps.cpp makes the list.
struct Embedded {
    const char *name;
    const char *start, *end;        // with a '\0' after the end
};
extern "C" const Embedded embedded_start[], embedded_end[];
const Embedded *find_embedded(const char *name);
bool embedded_folder(const char *name);     // is anything in a folder called that?

// The icon of each app in installed_apps, in the same order: size * size colours, or a size of 0.
struct EmbeddedIcon {
    int64_t size;
    const uint32_t *pixels;
};
extern "C" const EmbeddedIcon app_icons[];
