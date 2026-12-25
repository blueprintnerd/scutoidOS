#include "shell.h"

COMMAND(py, "a psuedo-python REPL") {
    if (argc > 1 && !find_script(argv[1])) { kprintf("py: no script called '%s'\n", argv[1]); return; }
    if (argc > 1) run_program("python", argc - 1, argv + 1);
    else {
        const char *args[] = {"-i"};
        run_program("python", 1, args);
    }
}
