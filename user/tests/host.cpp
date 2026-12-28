// Runs scone's Python on Linux, so it can be tested without booting anything.
// Stands in for the parts of user/lib that Python uses.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <malloc.h>
#include "py.h"
#include "scone.h"
#include "embedded.h"
#include "images.h"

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
void *krealloc(void *p, size_t n) {
    void *to = kmalloc(n);
    if (!to) return nullptr;
    size_t have = p ? malloc_usable_size(p) : 0;
    memcpy(to, p ? p : "", have < n ? have : n);
    kfree(p);
    return to;
}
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
bool run(const char *line, bool) { printf("[ran: %s]\n", line); return true; }
bool launch(const char *) { return true; }
bool start_program(const char *, int, const char *const *) { return true; }
bool started_by(const char *) { return false; }
static const AppInfo test_app = {"package", "Test", "", 0x123456, "package/main.py", true, false};
const AppList installed_apps = {&test_app, 1};
static const HelpPage test_page = {&test_app, "A title", "Some text\nand more"};
const HelpList help_pages = {&test_page, 1};
bool open_terminal() { return true; }

long readline(const char *prompt, char *buf, size_t cap, History *, void (*)(char *, size_t)) {
    printf("%s", prompt);
    if (!fgets(buf, static_cast<int>(cap), stdin)) return READ_EOF;
    size_t n = strlen(buf);
    if (n && buf[n - 1] == '\n') buf[--n] = '\0';
    return static_cast<long>(n);
}

// Files, for tests/scone/files.py: just enough to see that Python's side works.
#include <map>
static std::map<std::string, std::string> files;
char *load_file(const char *path, size_t *size, int64_t *error) {
    if (!files.count(path)) { *error = -7; return nullptr; }
    std::string &s = files[path];
    auto *data = static_cast<char *>(kmalloc(s.size() + 1));
    memcpy(data, s.c_str(), s.size() + 1);
    *size = s.size();
    return data;
}
int64_t save_file(const char *path, const void *data, size_t n) { files[path].assign(static_cast<const char *>(data), n); return 0; }
int64_t write_file(const char *path, const void *data, size_t n, int64_t) { files[path].append(static_cast<const char *>(data), n); return 0; }
bool next_file(const char *, FileInfo *f) {
    auto i = files.begin();
    for (int64_t k = f->position; k && i != files.end(); k--) ++i;
    if (i == files.end()) return false;
    f->position++;
    snprintf(f->name, sizeof f->name, "%s", i->first.c_str() + 1);
    return true;
}
int64_t file_info(const char *path, FileInfo *) { return files.count(path) ? 0 : -7; }
int64_t delete_file(const char *path) { return files.erase(path) ? 0 : -7; }
int64_t move_file(const char *a, const char *b) { files[b] = files[a]; files.erase(a); return 0; }
int64_t make_folder(const char *) { return -8; }
const char *error_text(int64_t e) { return e == -7 ? "not found" : "already exists"; }

static bool active;
bool gfx_begin() { return active = true; }
int gfx_open(const char *, int, int, const WindowStyle &) { active = true; return 1; }
bool gfx_change(const char *, int, int, const WindowStyle &) { return active; }
void gfx_select(int) {}
int screen_width() { return 1280; }
int screen_height() { return 800; }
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
void gfx_font(Font, int) {}
void gfx_symbol(int, int, Symbol s, int size, uint32_t) { printf("[symbol %c: %d]\n", static_cast<char>(s), size); }
void gfx_image(int x, int y, Image *i, int w, int h) { printf("[picture of %d x %d at %d, %d: %d, %d]\n", i->w, i->h, x, y, w, h); }
bool gfx_icon(int x, int y, const char *app, int size) { printf("[icon of %s at %d, %d: %d]\n", app, x, y, size); return !strcmp(app, "package"); }
void gfx_flush() {}
void gfx_cursor(bool) {}

static std::string slurp(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// "package/shapes/round.py" is in tests/scone/, and "qt.py" is in lib/.
const Embedded *find_embedded(const char *name) {
    static std::map<std::string, std::pair<std::string, Embedded>> seen;     // the interpreter keeps pointers to these
    auto &e = seen[name];
    std::string path = std::string(std::string(name).find('/') != std::string::npos ? "tests/scone/" : "lib/") + name;
    if (!std::filesystem::is_regular_file(path)) return nullptr;
    e.first = slurp(path);
    e.second = {seen.find(name)->first.c_str(), e.first.data(), e.first.data() + e.first.size()};
    return &e.second;
}
bool embedded_folder(const char *name) { return std::filesystem::is_directory(std::string("tests/scone/") + name); }

int main(int argc, char **argv) {
    py_stack_limit = reinterpret_cast<uintptr_t>(__builtin_frame_address(0)) - 7 * 1024 * 1024;
    if (argc < 2) { py_repl(); }
    else {
        std::string src = slurp(argv[1]);
        // tests/scone/package/main.py is an app of several files.
        std::string name = std::string(argv[1]).find("/package/") != std::string::npos ? "package/main.py" : "test";
        py_run(name.c_str(), src.data(), src.size(), argc - 1, argv + 1);
    }
    fflush(stdout);
    forget_images();
    if (used) { fprintf(stderr, "LEAK: %zu bytes still allocated\n", used); return 1; }
}
