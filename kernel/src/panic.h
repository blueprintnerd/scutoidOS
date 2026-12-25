#pragma once
#include "limine.h"

// The kernel only talks to the hardware itself when it's about to stop.
void panic_init(limine_framebuffer *fb);
[[noreturn, gnu::format(printf, 1, 2)]] void panic(const char *fmt, ...);
