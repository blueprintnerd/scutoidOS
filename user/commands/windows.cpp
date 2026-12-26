#include "shell.h"

COMMAND(terminal, "open another terminal, or run something in one: terminal guess") {
    if (argc < 2) { open_terminal(); return; }
    char line[512];
    size_t n = 0;
    line[0] = '\0';
    for (int i = 1; i < argc && n < sizeof line; i++) {
        bool spaces = false;                    // then it needs its quotes back
        for (const char *c = argv[i]; *c; c++) if (*c == ' ') spaces = true;
        n += static_cast<size_t>(ksnprintf(line + n, sizeof line - n, spaces ? "%s\"%s\"" : "%s%s", i > 1 ? " " : "", argv[i]));
    }
    launch(line);
}

COMMAND(apps, "list the apps") {
    for (const AppInfo &a : installed_apps) if (!a.hidden) kprintf("  \x1b[96m%-14s\x1b[0m %s%s%s\n", a.id, a.name, a.description[0] ? ": " : "", a.description);
}

COMMAND(windows, "list the open windows") {
    WindowInfo w = {};
    while (next_window(&w)) kprintf("%4d  %s%s\n", w.id, w.title, w.minimized ? "  (minimized)" : w.focused ? "  (in use)" : "");
}
