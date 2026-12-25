#include "script.h"
#include "klib.h"

const Script *find_script(const char *name) {
    for (const Script *s = scripts_start; s < scripts_end; s++)
        if (!strcmp(s->name, name)) return s;
    return nullptr;
}
