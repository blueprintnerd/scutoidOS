// Runs scone's Python on Linux, so it can be tested without booting anything.
// Stands in for the parts of user/lib that Python uses.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <malloc.h>
#include "py.h"
#include "scone.h"
#include "script.h"

volatile bool interrupt_requested;
static size_t used;
static const size_t total = 256u << 20;

void *kmalloc(size_t n) {
    if (used + n > total) return nullptr;
    void *p = malloc(n);
    used += malloc_usable_size(p);
    return p;
}
void kfree(void *p) { if (p) used -= malloc_usable_size(p); free(p); }
size_t heap_total() { return total; }
size_t heap_used() { return used; }

void console_write(const char *s, size_t n) { fwrite(s, 1, n, stdout); }
void print(const char *s) { console_write(s, strlen(s)); }
void kprintf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    print(buf);
}
void console_clear() {}
bool check_interrupt() { return false; }
uint64_t uptime_ms() { return 0; }
void sleep_ms(uint64_t) {}
Event next_event(uint64_t) { return {}; }
void input_clear() {}
int read_key() { return 'g'; }
void mouse_position(int *x, int *y) { *x = *y = 0; }
bool run_program(const char *, int, const char *const *argv) { printf("[ran: %s]\n", argv[2]); return true; }

long readline(const char *prompt, char *buf, size_t cap, History *, void (*)(char *, size_t)) {
    printf("%s", prompt);
    if (!fgets(buf, static_cast<int>(cap), stdin)) return READ_EOF;
    size_t n = strlen(buf);
    if (n && buf[n - 1] == '\n') buf[--n] = '\0';
    return static_cast<long>(n);
}

static bool active;
bool gfx_begin() { return active = true; }
void gfx_end() { active = false; }
bool gfx_active() { return active; }
int gfx_width() { return 1280; }
int gfx_height() { return 800; }
void gfx_clip(int, int, int, int) {}
void gfx_rect(int, int, int, int, int, uint32_t) {}
uint32_t gfx_get(int, int) { return 0; }
void gfx_line(int, int, int, int, uint32_t) {}
void gfx_ellipse(int, int, int, int, uint32_t, bool) {}
void gfx_text(int, int, const char *, size_t, uint32_t, int) {}
int gfx_text_width(const char *, size_t n, int scale) { return static_cast<int>(n) * 8 * scale; }
void gfx_font(Font) {}
void gfx_flush() {}
void gfx_cursor(bool) {}

static std::string slurp(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

const Script *find_script(const char *name) {
    static std::string text;
    static Script s;
    text = slurp(std::string("scripts/") + name + ".py");
    if (text.empty()) return nullptr;
    s = {name, text.data(), text.data() + text.size()};
    return &s;
}

int main(int argc, char **argv) {
    py_stack_limit = reinterpret_cast<uintptr_t>(__builtin_frame_address(0)) - 7 * 1024 * 1024;
    if (argc < 2) { py_repl(); }
    else {
        std::string src = slurp(argv[1]);
        py_run("test", src.data(), src.size(), argc - 1, argv + 1);
    }
    fflush(stdout);
    if (used) { fprintf(stderr, "LEAK: %zu bytes still allocated\n", used); return 1; }
}
