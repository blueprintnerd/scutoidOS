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

Image *app_icon(const char *id) {
    static Image *icons;                // one for each app
    const AppInfo *app = find_app(id);
    if (!app) return nullptr;
    auto at = app - installed_apps.first;
    const EmbeddedIcon &from = app_icons[at];
    if (!from.size) return nullptr;
    if (!icons) {
        size_t bytes = static_cast<size_t>(installed_apps.count) * sizeof(Image);
        icons = static_cast<Image *>(kmalloc(bytes));
        if (!icons) return nullptr;
        memset(icons, 0, bytes);
    }
    Image &icon = icons[at];
    if (!icon.pixels) {
        icon.w = icon.h = static_cast<int>(from.size);
        icon.pixels = const_cast<uint32_t *>(from.pixels);
        icon.smooth = true;
    }
    return &icon;
}

bool gfx_icon(int x, int y, const char *app, int size) {
    Image *icon = app_icon(app);
    if (icon) gfx_image(x, y, icon, size, size);
    return icon;
}

const char *app_file(const char *name, size_t *size) {
    const Embedded *e = find_embedded(name);
    if (size) *size = e ? static_cast<size_t>(e->end - e->start) : 0;
    return e ? e->start : nullptr;
}
