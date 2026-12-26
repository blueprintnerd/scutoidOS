#include "abi.h"
#include "embedded.h"
#include "py.h"
#include "scone.h"

// The python program. argv[0] is the name of an app, or -i for the prompt.
int main(int argc, char **argv) {
    py_stack_limit = USER_STACK_TOP - USER_STACK_MAX / 8 * 7;
    const AppInfo *app = argc ? find_app(argv[0]) : nullptr;
    const Embedded *e = app ? find_embedded(app->python) : nullptr;
    if (e) py_run(e->name, e->start, static_cast<size_t>(e->end - e->start), argc, argv);
    else py_repl();
    return 0;
}
