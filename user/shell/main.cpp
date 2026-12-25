#include "shell.h"

namespace {

constexpr int MAX_ARGS = 32;
constexpr size_t LINE = 512;

const Command *find_command(const char *name) {
    for (const Command *c = commands_start; c < commands_end; c++)
        if (!strcmp(c->name, name)) return c;
    return nullptr;
}

bool find_program(const char *name) {
    for (const char *const *p = program_list; *p; p++) if (!strcmp(*p, name)) return true;
    return false;
}

// Split on spaces in place. "Double quotes" keep spaces together.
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

// Tab: finish the first word if only one thing matches.
void complete(char *buf, size_t cap) {
    size_t n = strlen(buf);
    const char *match = nullptr;
    int matches = 0;
    auto consider = [&](const char *name) {
        if (!strncmp(name, buf, n)) { match = name; matches++; }
    };
    if (!n) return;
    for (const Command *c = commands_start; c < commands_end; c++) consider(c->name);
    for (const char *const *p = program_list; *p; p++) consider(*p);
    for (const Script *s = scripts_start; s < scripts_end; s++) consider(s->name);
    if (matches == 1 && strlen(match) + 2 <= cap) ksnprintf(buf, cap, "%s ", match);
}

}

// Run one line. Each command is a new process: `shell -c line` for the ones in
// user/commands, the program itself for user/programs, or python for scripts.
static void run_line(const char *line) {
    char copy[LINE];
    char *argv[MAX_ARGS + 1];
    ksnprintf(copy, sizeof copy, "%s", line);
    int argc = split(copy, argv);
    if (!argc) return;
    if (find_command(argv[0])) {
        const char *args[] = {"shell", "-c", line};
        run_program("shell", 3, args);
    } else if (find_program(argv[0])) {
        run_program(argv[0], argc, argv);
    } else if (find_script(argv[0])) {
        run_program("python", argc, argv);
    } else kprintf("\x1b[91m%s: unknown command\x1b[0m (try 'help')\n", argv[0]);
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

    print("\n  \x1b[93mscone\x1b[0m\n  Type 'help' for commands, or 'py' for Python.\n\n");
    static History history;
    char line[LINE];
    for (;;)
        if (readline("\x1b[92mscone\x1b[0m> ", line, sizeof line, &history, complete) >= 0) run_line(line);
}
