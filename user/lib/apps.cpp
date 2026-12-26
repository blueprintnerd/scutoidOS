#include "embedded.h"
#include "scone.h"

const AppInfo *find_app(const char *id) {
    for (const AppInfo &a : installed_apps) if (!strcmp(a.id, id)) return &a;
    return nullptr;
}

const Embedded *find_embedded(const char *name) {
    for (const Embedded *e = embedded_start; e < embedded_end; e++) if (!strcmp(e->name, name)) return e;
    return nullptr;
}

bool embedded_folder(const char *name) {
    size_t n = strlen(name);
    for (const Embedded *e = embedded_start; e < embedded_end; e++)
        if (!strncmp(e->name, name, n) && e->name[n] == '/') return true;
    return false;
}

const char *app_file(const char *name, size_t *size) {
    const Embedded *e = find_embedded(name);
    if (size) *size = e ? static_cast<size_t>(e->end - e->start) : 0;
    return e ? e->start : nullptr;
}
