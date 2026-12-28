#include "images.h"
#include "embedded.h"

// Pictures. stb_image understands the formats; this finds the files, turns photos the right way up,
// and changes sizes. gfx_image() in gfx.cpp does the drawing.

#if !__STDC_HOSTED__                // what the compiler's headers would get from a C library
#define _MM_MALLOC_H_INCLUDED
static inline int abs(int n) { return n < 0 ? -n : n; }
#endif

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 16384
#define STBI_ASSERT(x) ((void)0)
#define STBI_MALLOC(n) kmalloc(n)
#define STBI_REALLOC(p, n) krealloc(p, n)
#define STBI_FREE(p) kfree(p)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop

// A picture at one size it was drawn at, the latest first. The colours come after it.
struct ImageSize {
    ImageSize *next;
    int w, h;
    uint32_t *pixels() { return reinterpret_cast<uint32_t *>(this + 1); }
};
constexpr int MOST_SIZES = 8;

namespace {

size_t bytes_of(int w, int h) { return static_cast<size_t>(w) * static_cast<size_t>(h) * 4; }

// ---- which way up a photo goes ----

// Cameras save photos sideways, with a note saying how to turn them: 1 to 8, where 1 is as it is.
int orientation(const uint8_t *d, size_t size) {
    if (size < 4 || d[0] != 0xFF || d[1] != 0xD8) return 1;
    for (size_t at = 2; at + 4 <= size && d[at] == 0xFF && d[at + 1] != 0xDA; ) {
        size_t length = static_cast<size_t>(d[at + 2] << 8 | d[at + 3]);
        if (length < 2 || at + 2 + length > size) return 1;
        const uint8_t *e = d + at + 4;
        size_t n = length - 2;
        if (d[at + 1] != 0xE1 || n < 14 || memcmp(e, "Exif\0", 6)) { at += 2 + length; continue; }
        e += 6;
        n -= 6;
        bool little = e[0] == 'I';
        auto two = [&](size_t i) { return static_cast<size_t>(little ? e[i] | e[i + 1] << 8 : e[i] << 8 | e[i + 1]); };
        auto four = [&](size_t i) { return little ? two(i) | two(i + 2) << 16 : two(i) << 16 | two(i + 2); };
        size_t table = four(4);
        if (table + 2 > n) return 1;
        size_t count = two(table);
        for (size_t i = 0; i < count && table + 2 + (i + 1) * 12 <= n; i++) {
            size_t entry = table + 2 + i * 12;
            if (two(entry) == 0x0112) return two(entry + 8) >= 1 && two(entry + 8) <= 8 ? static_cast<int>(two(entry + 8)) : 1;
        }
        return 1;
    }
    return 1;
}

bool turn(Image *image, int how) {
    if (how == 1) return true;
    int w = image->w, h = image->h;
    bool sideways = how >= 5;
    int new_w = sideways ? h : w, new_h = sideways ? w : h;
    auto *to = static_cast<uint32_t *>(kmalloc(bytes_of(w, h)));
    if (!to) return false;
    bool flip_x = how == 2 || how == 3 || how == 7 || how == 8, flip_y = how == 3 || how == 4 || how == 6 || how == 7;
    for (int y = 0; y < new_h; y++)
        for (int x = 0; x < new_w; x++) {
            int from_x = sideways ? y : x, from_y = sideways ? x : y;
            if (flip_x) from_x = w - 1 - from_x;
            if (flip_y) from_y = h - 1 - from_y;
            to[static_cast<size_t>(y) * static_cast<size_t>(new_w) + static_cast<size_t>(x)] =
                image->pixels[static_cast<size_t>(from_y) * static_cast<size_t>(w) + static_cast<size_t>(from_x)];
        }
    kfree(image->pixels);
    image->pixels = to;
    image->w = new_w;
    image->h = new_h;
    return true;
}

// ---- changing the size ----

// Each new pixel is an average of the old ones around it, with the nearest counting most.
// The shares of one pixel add up to exactly 65536, so plain areas keep their colour.
struct Shares {
    struct Range { int first, count; };
    Range *ranges;
    uint32_t *shares;       // `most` for each pixel
    int most;
    bool make(int from, int to) {
        double scale = static_cast<double>(from) / to, reach = scale > 1 ? scale : 1;
        most = static_cast<int>(reach * 2) + 3;
        ranges = static_cast<Range *>(kmalloc(static_cast<size_t>(to) * sizeof(Range)));
        shares = static_cast<uint32_t *>(kmalloc(static_cast<size_t>(to) * static_cast<size_t>(most) * 4));
        if (!ranges || !shares) return false;
        for (int i = 0; i < to; i++) {
            double centre = (i + 0.5) * scale, total = 0, sum = 0;
            int first = centre - reach + 0.5 > 0 ? static_cast<int>(centre - reach + 0.5) : 0;
            int end = static_cast<int>(centre + reach + 0.5);
            if (end > from) end = from;
            auto share = [&](int k) {
                double away = k + 0.5 - centre;
                double s = 1 - (away < 0 ? -away : away) / reach;
                return s > 0 ? s : 0;
            };
            for (int k = first; k < end; k++) total += share(k);
            uint32_t given = 0, *out = shares + static_cast<size_t>(i) * static_cast<size_t>(most);
            for (int k = first; k < end; k++) {
                sum += share(k);
                uint32_t so_far = k == end - 1 ? 65536 : static_cast<uint32_t>(sum / total * 65536 + 0.5);
                *out++ = so_far - given;
                given = so_far;
            }
            ranges[i] = {first, end - first};
        }
        return true;
    }
    const uint32_t *of(int i) const { return shares + static_cast<size_t>(i) * static_cast<size_t>(most); }
    ~Shares() { kfree(ranges); kfree(shares); }
};

// Sideways first, into `middle`, then up and down. In there, colours are multiplied by how solid they
// are, so that see-through pixels don't leak whatever colour they have underneath. 255 is 65280.
bool resize(const Image *image, uint32_t *to, int w, int h) {
    Shares across = {}, down = {};
    size_t row = static_cast<size_t>(w) * 4;
    auto *middle = static_cast<uint16_t *>(kmalloc(row * static_cast<size_t>(image->h) * 2));
    auto *sums = static_cast<uint32_t *>(kmalloc(row * 4));
    bool good = middle && sums && across.make(image->w, w) && down.make(image->h, h);
    for (int y = 0; good && y < image->h; y++) {
        const uint32_t *from = image->pixels + static_cast<size_t>(y) * static_cast<size_t>(image->w);
        uint16_t *out = middle + row * static_cast<size_t>(y);
        for (int x = 0; x < w; x++, out += 4) {
            const uint32_t *share = across.of(x);
            uint64_t a = 0, r = 0, g = 0, b = 0;
            for (int k = 0; k < across.ranges[x].count; k++) {
                uint32_t c = from[across.ranges[x].first + k];
                uint64_t solid = uint64_t{share[k]} * (c >> 24);
                a += solid;
                r += solid * (c >> 16 & 255);
                g += solid * (c >> 8 & 255);
                b += solid * (c & 255);
            }
            // The most each can be is 65536 * 255, and for colours another * 255.
            out[0] = static_cast<uint16_t>((a + 128) >> 8);
            out[1] = static_cast<uint16_t>((r + 255 * 128) / (255 * 256));
            out[2] = static_cast<uint16_t>((g + 255 * 128) / (255 * 256));
            out[3] = static_cast<uint16_t>((b + 255 * 128) / (255 * 256));
        }
    }
    for (int y = 0; good && y < h; y++) {
        const uint32_t *share = down.of(y);
        for (size_t i = 0; i < row; i++) sums[i] = 32768;
        for (int k = 0; k < down.ranges[y].count; k++) {
            const uint16_t *from = middle + row * static_cast<size_t>(down.ranges[y].first + k);
            for (size_t i = 0; i < row; i++) sums[i] += from[i] * share[k];
        }
        for (int x = 0; x < w; x++) {
            const uint32_t *s = sums + x * 4;
            uint32_t a = s[0] >> 16;
            auto colour = [&](uint32_t v) { v = ((v >> 16) * 255 + a / 2) / a; return v > 255 ? 255 : v; };
            *to++ = a < 128 ? 0 : (a + 128) >> 8 << 24 | colour(s[1]) << 16 | colour(s[2]) << 8 | colour(s[3]);
        }
    }
    kfree(middle);
    kfree(sums);
    return good;
}

// ---- pictures that are asked for by name ----

struct Known {
    Known *next;
    Image *image;
    const char *problem;        // why there's no image
    uint64_t used, checked;     // when it was last asked for, and compared with the disk
    uint64_t size;
    int64_t modified, error;
    char name[];
};
Known *known;
uint64_t asked;

size_t memory_of(const Image *i) {
    if (!i) return 0;
    size_t total = bytes_of(i->w, i->h);
    for (const ImageSize *s = i->sizes; s; s = s->next) total += bytes_of(s->w, s->h);
    return total;
}

// Forgets the ones that haven't been drawn for longest, once they take up a quarter of the memory.
void make_room(const Known *keep) {
    for (;;) {
        size_t total = 0;
        Known **oldest = nullptr;
        for (Known **k = &known; *k; k = &(*k)->next) {
            total += memory_of((*k)->image);
            if (*k != keep && (*k)->image && (!oldest || (*k)->used < (*oldest)->used)) oldest = k;
        }
        if (total <= heap_total() / 4 || !oldest) return;
        Known *gone = *oldest;
        *oldest = gone->next;
        free_image(gone->image);
        kfree(gone);
    }
}

}

const uint32_t *image_at_size(Image *image, int w, int h) {
    if (w == image->w && h == image->h) return image->pixels;
    if (!image->smooth || w > 8192 || h > 8192) return nullptr;
    ImageSize **at = &image->sizes, *s = nullptr;
    for (int n = 1; *at; n++, at = &(*at)->next) {
        bool found = (*at)->w == w && (*at)->h == h;
        if (!found && n < MOST_SIZES) continue;
        s = *at;                    // this size, or the one that's been unused for longest
        *at = s->next;
        if (!found) { kfree(s); s = nullptr; }
        break;
    }
    if (!s) {
        s = static_cast<ImageSize *>(kmalloc(sizeof(ImageSize) + bytes_of(w, h)));
        if (!s) return nullptr;
        if (!resize(image, s->pixels(), w, h)) { kfree(s); return nullptr; }
        s->w = w;
        s->h = h;
    }
    s->next = image->sizes;
    image->sizes = s;
    return s->pixels();
}

Image *decode_image(const void *data, size_t size, const char **problem) {
    const char *ignored;
    if (!problem) problem = &ignored;
    *problem = "there isn't enough memory for it";
    auto *image = static_cast<Image *>(kmalloc(sizeof(Image)));
    if (!image || size > 0x7FFFFFFF) { kfree(image); return nullptr; }
    *image = {};
    auto *bytes = static_cast<const uint8_t *>(data);
    int channels;
    image->pixels = reinterpret_cast<uint32_t *>(
        stbi_load_from_memory(bytes, static_cast<int>(size), &image->w, &image->h, &channels, 4));
    if (!image->pixels) {
        const char *why = stbi_failure_reason();
        if (!why || !strcmp(why, "unknown image type")) *problem = "it isn't a PNG, JPEG, BMP or GIF";
        else if (!strcmp(why, "too large")) *problem = "it's too big";
        else if (strcmp(why, "outofmem")) *problem = "it's damaged, or an unusual kind that scone can't read";
        kfree(image);
        return nullptr;
    }
    size_t count = static_cast<size_t>(image->w) * static_cast<size_t>(image->h);
    for (size_t i = 0; i < count; i++) {        // red comes first in the file, and blue in our colours
        uint32_t c = image->pixels[i];
        image->pixels[i] = (c & 0xFF00FF00) | (c & 0xFF) << 16 | (c >> 16 & 0xFF);
    }
    if (!turn(image, orientation(bytes, size))) { free_image(image); return nullptr; }
    *problem = nullptr;
    return image;
}

static Image *load(const char *name, const char *folder, const char **problem) {
    if (name[0] == '/') {
        size_t size;
        int64_t error;
        char *data = load_file(name, &size, &error);
        if (!data) { *problem = error_text(error); return nullptr; }
        Image *image = decode_image(data, size, problem);
        kfree(data);
        return image;
    }
    char path[256];
    ksnprintf(path, sizeof path, "%s%s", folder, name);
    const Embedded *e = find_embedded(path);
    if (e) return decode_image(e->start, static_cast<size_t>(e->end - e->start), problem);
    *problem = "it isn't in the app's folder. If it's on the disk, start the name with a /";
    return nullptr;
}

Image *load_image(const char *name, const char **problem) {
    const char *ignored;
    return load(name, "", problem ? problem : &ignored);
}

void image_changed(Image *image) {
    while (ImageSize *s = image->sizes) {
        image->sizes = s->next;
        kfree(s);
    }
}

void free_image(Image *image) {
    if (!image) return;
    image_changed(image);
    kfree(image->pixels);
    kfree(image);
}

Image *known_image(const char *name, const char **problem, const char *folder) {
    const char *ignored;
    if (!problem) problem = &ignored;
    Known *k = known;
    while (k && strcmp(k->name, name)) k = k->next;
    bool fresh = !k;
    if (fresh) {
        size_t n = strlen(name) + 1;
        k = static_cast<Known *>(kmalloc(sizeof(Known) + n));
        if (!k) { *problem = "there isn't enough memory for it"; return nullptr; }
        *k = {};
        memcpy(k->name, name, n);
        k->next = known;
        known = k;
    }
    k->used = ++asked;
    // Has the file changed? Asking the disk takes a moment, so only once a second.
    uint64_t now = uptime_ms();
    if (name[0] == '/' && (fresh || now - k->checked >= 1000)) {
        FileInfo f = {};
        int64_t error = file_info(name, &f);
        if (error || f.size != k->size || f.modified != k->modified || error != k->error) fresh = true;
        k->checked = now;
        k->size = f.size;
        k->modified = f.modified;
        k->error = error;
    }
    if (fresh) {
        free_image(k->image);
        k->image = load(name, folder, &k->problem);
    }
    make_room(k);
    *problem = k->problem;
    return k->image;
}

void forget_images() {
    while (Known *k = known) {
        known = k->next;
        free_image(k->image);
        kfree(k);
    }
}

bool image_size(const char *name, int *w, int *h) {
    const Image *image = known_image(name, nullptr);
    *w = image ? image->w : 0;
    *h = image ? image->h : 0;
    return image;
}
