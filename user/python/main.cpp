#include "abi.h"
#include "py.h"
#include "scone.h"
#include "script.h"

// The python program. argv[0] is the name of a script, or -i for the prompt.
int main(int argc, char **argv) {
    py_stack_limit = USER_STACK_TOP - USER_STACK_MAX / 8 * 7;
    const Script *s = argc ? find_script(argv[0]) : nullptr;
    if (s) py_run(s->name, s->start, static_cast<size_t>(s->end - s->start), argc, argv);
    else py_repl();
    return 0;
}
