#include "fonts.h"

// The font files come from user/fonts/ (see fontfiles.S). The hard part is done
// by stb_truetype, which only needs a few things from a C library.

static double square_root(double x) { __asm__ ("sqrtsd %0, %0" : "+x"(x)); return x; }
static int round_down(double x) { int i = static_cast<int>(x); return i > x ? i - 1 : i; }
static int round_up(double x) { int i = static_cast<int>(x); return i < x ? i + 1 : i; }
static double unused(double, double = 0) { return 0; }      // for features we don't use

#define STBTT_ifloor(x) round_down(x)
#define STBTT_iceil(x) round_up(x)
#define STBTT_sqrt(x) square_root(x)
#define STBTT_pow(x, y) unused(x, y)
#define STBTT_fmod(x, y) unused(x, y)
#define STBTT_cos(x) unused(x)
#define STBTT_acos(x) unused(x)
#define STBTT_fabs(x) __builtin_fabs(x)
#define STBTT_malloc(x, u) ((void)(u), kmalloc(x))
#define STBTT_free(x, u) ((void)(u), kfree(x))
#define STBTT_assert(x) ((void)0)
#define STBTT_strlen(x) strlen(x)
#define STBTT_memcpy memcpy
#define STBTT_memset memset
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_truetype.h"
#pragma GCC diagnostic pop

extern "C" const unsigned char font_sans[], font_bold[], font_mono[];

namespace {

constexpr int FIRST = 32, COUNT = 95;       // printable ASCII

struct Face {
    Font font;
    int size;                               // 0: unused
    uint32_t used;                          // when it was last asked for
    Glyph glyphs[COUNT];
    bool ready[COUNT];
};

// The sizes in use. If a program uses more than this, the oldest is dropped.
constexpr int FACES = 12;
Face *faces[FACES];
uint32_t uses;

stbtt_fontinfo infos[3];
bool loaded[3];

const stbtt_fontinfo *load(Font font) {
    if (!loaded[font]) {
        const unsigned char *data = font == FONT_MONO ? font_mono : font == FONT_BOLD ? font_bold : font_sans;
        if (!stbtt_InitFont(&infos[font], data, 0)) return nullptr;
        loaded[font] = true;
    }
    return &infos[font];
}

Face *find_face(Font font, int size) {
    int oldest = 0;
    for (int i = 0; i < FACES; i++) {
        Face *f = faces[i];
        if (f && f->size == size && f->font == font) { f->used = ++uses; return f; }
        if (!faces[oldest]) continue;
        if (!f || f->used < faces[oldest]->used) oldest = i;
    }
    Face *&f = faces[oldest];
    if (!f) f = static_cast<Face *>(kmalloc(sizeof(Face)));
    else for (int i = 0; i < COUNT; i++) if (f->ready[i]) kfree(const_cast<uint8_t *>(f->glyphs[i].alpha));
    if (!f) return nullptr;
    memset(static_cast<void *>(f), 0, sizeof *f);
    f->font = font;
    f->size = size;
    f->used = ++uses;
    return f;
}

}

const Glyph *font_glyph(Font font, int size, char c) {
    static const Glyph nothing = {};
    if (font < FONT_SANS || font > FONT_MONO) font = FONT_SANS;
    if (size < 1) size = 1;
    if (size > 1000) size = 1000;
    int i = static_cast<unsigned char>(c) - FIRST;
    if (i < 0 || i >= COUNT) i = '?' - FIRST;
    const stbtt_fontinfo *info = load(font);
    Face *f = info ? find_face(font, size) : nullptr;
    if (!f) return &nothing;
    Glyph &g = f->glyphs[i];
    if (f->ready[i]) return &g;

    float scale = stbtt_ScaleForMappingEmToPixels(info, static_cast<float>(size));
    int id = stbtt_FindGlyphIndex(info, i + FIRST), advance, left, x0, y0, x1, y1;
    stbtt_GetGlyphHMetrics(info, id, &advance, &left);
    stbtt_GetGlyphBitmapBox(info, id, scale, scale, &x0, &y0, &x1, &y1);
    g.advance = round_down(static_cast<double>(advance) * scale + 0.5);
    g.x = x0;
    g.y = y0;
    int w = x1 - x0, h = y1 - y0;
    if (w > 0 && h > 0) {
        auto *pixels = static_cast<uint8_t *>(kmalloc(static_cast<size_t>(w) * static_cast<size_t>(h)));
        if (!pixels) return &g;             // no memory: a blank space this time
        stbtt_MakeGlyphBitmap(info, pixels, w, h, w, scale, scale, id);
        g.alpha = pixels;
        g.width = w;
        g.height = h;
    }
    f->ready[i] = true;
    return &g;
}
