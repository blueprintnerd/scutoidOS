#include "shell.h"
#include "sys.h"

namespace {

constexpr int MAX_ARGS = 32;
constexpr size_t LINE = 512;

const Command *find_command(const char *name) {
    for (const Command *c = commands_start; c < commands_end; c++)
        if (!strcmp(c->name, name)) return c;
    return nullptr;
}

int split(char *s, char **argv) {
    int argc = 0;
    while (argc < MAX_ARGS) {
        while (*s == ' ') s++;
        if (!*s) break;
        argv[argc++] = s;
        char *out = s;
        bool quoted = false;
        for (; *s && (quoted || *s != ' '); s++) {
            if (*s == '"') quoted = !quoted;
            else *out++ = *s;
        }
        if (*s) s++;
        *out = '\0';
    }
    return argc;
}

void complete(char *buf, size_t cap) {
    size_t n = strlen(buf);
    const char *match = nullptr;
    int matches = 0;
    auto consider = [&](const char *name) {
        if (!strncmp(name, buf, n)) { match = name; matches++; }
    };
    if (!n) return;
    for (const Command *c = commands_start; c < commands_end; c++) consider(c->name);
    for (const AppInfo &a : installed_apps) if (!a.hidden) consider(a.id);
    if (matches == 1 && strlen(match) + 2 <= cap) ksnprintf(buf, cap, "%s ", match);
}

}

// An app with a mistake in it isn't in this build.
static void say_left_out(const LeftOutApp &app) { kprintf("\x1b[93m%s was left out of this build:\x1b[0m %s\n", app.id, app.why); }

// Run one line. Each command is a new process: `shell -c line` for the ones in
// user/commands, or the app itself for user/apps.
static void run_line(const char *line) {
    char copy[LINE];
    char *argv[MAX_ARGS + 1];
    ksnprintf(copy, sizeof copy, "%s", line);
    int argc = split(copy, argv);
    if (!argc) return;
    // Ending with & means don't wait for it.
    size_t last = strlen(line);
    while (last && line[last - 1] == ' ') last--;
    if (last && line[last - 1] == '&') {
        ksnprintf(copy, last, "%s", line);
        run_in_background(copy);
        return;
    }
    if (find_command(argv[0])) {
        const char *args[] = {"shell", "-c", line};
        run_program("shell", 3, args);
    } else if (const AppInfo *app = find_app(argv[0]); app && !app->hidden) {
        run_program(argv[0], argc, argv);
    } else {
        for (const LeftOutApp &app : left_out_apps) if (!strcmp(app.id, argv[0])) { say_left_out(app); return; }
        kprintf("\x1b[91m%s: unknown command\x1b[0m (try 'help')\n", argv[0]);
    }
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "-c")) {
        char *args[MAX_ARGS + 1];
        char copy[LINE];                // split() cuts it up, and run_line() needs it whole
        ksnprintf(copy, sizeof copy, "%s", argv[2]);
        int n = split(copy, args);
        if (!n) return 0;
        args[n] = nullptr;
        const Command *c = find_command(args[0]);
        if (c) c->run(n, args);
        else run_line(argv[2]);
        return 0;
    }

    // A terminal in a window can be left with exit or Ctrl+D. The main one is always there.
    bool window = argc == 2 && !strcmp(argv[1], "-w");
    print("\n  \x1b[97mscutoidOS\x1b[0m\n  Type 'help' for commands\n\n");
    if (!window && left_out_apps.count) {
        for (const LeftOutApp &app : left_out_apps) { print("  "); say_left_out(app); }
        print("\n");
    }
    static History history;
    char line[LINE];
    for (;;) {
        long n = readline("\x1b[92mscutoidOS\x1b[0m> ", line, sizeof line, &history, complete);
        if (window && (n == READ_EOF || (n >= 0 && !strcmp(line, "exit")))) return 0;
        if (n >= 0) run_line(line);
    }
}
