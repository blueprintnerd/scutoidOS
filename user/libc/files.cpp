// FILE, for C programs. A path that doesn't start with / is first looked for among
// the files in the app's own folder (as app_file() does), and then on the disk.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "embedded.h"
#include "scone.h"

struct FILE {
    enum Kind { DISK, APP, TERMINAL, CLOSED } kind = DISK;
    char path[256] = {};
    char *data = nullptr;       // all of it. Null until it's needed
    size_t size = 0, room = 0, at = 0;
    bool can_read = false, can_write = false, append = false, changed = false, ended = false, failed = false;
    FILE *next = nullptr;
};

static FILE terminal[3] = {{.kind = FILE::TERMINAL, .can_read = true}, {.kind = FILE::TERMINAL, .can_write = true}, {.kind = FILE::TERMINAL, .can_write = true}};
static FILE *open_files;
static char folder[256] = "/";

static int fail(int64_t error) {
    switch (error) {
    case -7: errno = ENOENT; break;             // these are in shared/abi.h
    case -8: errno = EEXIST; break;
    case -9: errno = EISDIR; break;
    case -10: errno = ENOTDIR; break;
    case -13: errno = ENOSPC; break;
    default: errno = EIO;
    }
    return -1;
}

static const char *without_dots(const char *path) {
    while (path[0] == '.' && path[1] == '/') { path += 2; while (*path == '/') path++; }
    return strcmp(path, ".") ? path : "";
}
static bool full_path(char (&out)[256], const char *path) {
    path = without_dots(path);
    return snprintf(out, sizeof out, "%s%s", *path == '/' ? "" : folder, path) < static_cast<int>(sizeof out);
}

static const Embedded *in_app(const char *path) {
    path = without_dots(path);
    for (const Embedded *e = embedded_start; e < embedded_end; e++) if (!strcasecmp(e->name, path)) return e;
    return nullptr;
}

// Makes sure what's in the file is in memory.
static bool ready(FILE *f) {
    if (f->data || f->kind != FILE::DISK) return true;
    int64_t error;
    f->data = load_file(f->path, &f->size, &error);
    f->room = f->size;
    if (!f->data) { f->failed = true; fail(error); }
    return f->data;
}

extern "C" {

FILE *stdin = &terminal[0], *stdout = &terminal[1], *stderr = &terminal[2];

FILE *fopen(const char *path, const char *mode) {
    bool plus = strchr(mode, '+');
    auto *f = static_cast<FILE *>(calloc(1, sizeof(FILE)));
    if (!f) { errno = ENOMEM; return nullptr; }
    f->can_read = *mode == 'r' || plus;
    f->can_write = *mode != 'r' || plus;
    f->append = *mode == 'a';
    if (const Embedded *e = f->can_write ? nullptr : in_app(path)) {
        f->kind = FILE::APP;
        f->data = const_cast<char *>(e->start);
        f->size = static_cast<size_t>(e->end - e->start);
    } else {
        int64_t r = full_path(f->path, path) ? 0 : -1;
        FileInfo info;
        if (!r) r = file_info(f->path, &info);
        if (!r && info.folder) r = -9;
        if (!r) f->size = info.size;
        if (*mode == 'w' || (*mode == 'a' && r == -7)) {
            if (!r || r == -7) r = save_file(f->path, "", 0);       // so we find out now if it can't be written
            f->size = 0;
            r = r < 0 ? r : 0;
        }
        if (r) { fail(r); free(f); return nullptr; }
    }
    f->next = open_files;
    open_files = f;
    return f;
}

int fflush(FILE *f) {
    if (!f) {
        int result = 0;
        for (f = open_files; f; f = f->next) if (fflush(f)) result = EOF;
        return result;
    }
    if (!f->changed) return 0;
    f->changed = false;
    int64_t r = save_file(f->path, f->data, f->size);
    if (r < 0) { f->failed = true; fail(r); return EOF; }
    return 0;
}

int fclose(FILE *f) {
    int result = fflush(f);
    if (f >= terminal && f < terminal + 3) { f->kind = FILE::CLOSED; f->can_read = f->can_write = false; return result; }
    if (f->kind == FILE::DISK) kfree(f->data);
    FILE **p = &open_files;
    while (*p != f) p = &(*p)->next;
    *p = f->next;
    free(f);
    return result;
}

size_t fread(void *to, size_t size, size_t count, FILE *f) {
    if (!f->can_read || f->kind == FILE::TERMINAL || !size || !count || !ready(f)) return 0;
    size_t left = f->at < f->size ? f->size - f->at : 0, whole = left / size;
    size_t bytes = whole < count ? left : size * count;
    if (whole < count) f->ended = true;
    memcpy(to, f->data + f->at, bytes);
    f->at += bytes;
    return bytes / size;
}

size_t fwrite(const void *from, size_t size, size_t count, FILE *f) {
    size_t bytes = size * count;
    if (!f->can_write || !bytes) return 0;
    if (f->kind == FILE::TERMINAL) { console_write(static_cast<const char *>(from), bytes); return count; }
    if (!f->data && f->size && !ready(f)) return 0;
    if (f->append) f->at = f->size;
    size_t end = f->at + bytes;
    if (end > f->room || !f->data) {
        size_t room = end * 2 + 256;
        auto *bigger = static_cast<char *>(krealloc(f->data, room));
        if (!bigger) { f->failed = true; errno = ENOMEM; return 0; }
        f->data = bigger;
        f->room = room;
    }
    if (f->at > f->size) memset(f->data + f->size, 0, f->at - f->size);     // after fseek() past the end
    memcpy(f->data + f->at, from, bytes);
    f->at = end;
    if (end > f->size) f->size = end;
    f->changed = true;
    return count;
}

int fseek(FILE *f, long offset, int from) {
    if (f->kind >= FILE::TERMINAL) return -1;
    long to = offset + (from == SEEK_CUR ? static_cast<long>(f->at) : from == SEEK_END ? static_cast<long>(f->size) : 0);
    if (to < 0) { errno = EINVAL; return -1; }
    f->at = static_cast<size_t>(to);
    f->ended = false;
    return 0;
}
long ftell(FILE *f) { return static_cast<long>(f->at); }
void rewind(FILE *f) { fseek(f, 0, SEEK_SET); f->failed = false; }
int feof(FILE *f) { return f->ended; }
int ferror(FILE *f) { return f->failed; }

int fgetc(FILE *f) {
    unsigned char c;
    return fread(&c, 1, 1, f) ? c : EOF;
}
char *fgets(char *to, int size, FILE *f) {
    if (size < 2) return nullptr;
    if (f->kind == FILE::TERMINAL) {
        if (!f->can_read) return nullptr;
        long n = readline("", to, static_cast<size_t>(size) - 1);
        if (n < 0) { f->ended = true; return nullptr; }
        strcpy(to + n, "\n");
        return to;
    }
    int n = 0, c = 0;
    while (n < size - 1 && c != '\n' && (c = fgetc(f)) != EOF) to[n++] = static_cast<char>(c);
    to[n] = '\0';
    return n ? to : nullptr;
}
int fputc(int c, FILE *f) {
    char letter = static_cast<char>(c);
    return fwrite(&letter, 1, 1, f) ? static_cast<unsigned char>(letter) : EOF;
}
int fputs(const char *s, FILE *f) { return fwrite(s, 1, strlen(s), f) == strlen(s) ? 0 : EOF; }
int putchar(int c) { return fputc(c, stdout); }
int puts(const char *s) { return fputs(s, stdout) || fputc('\n', stdout) == EOF ? EOF : 0; }

int vfprintf(FILE *f, const char *format, va_list args) {
    if (!f->can_write) return -1;
    char small[512], *text = small;
    va_list again;
    va_copy(again, args);
    int n = vsnprintf(small, sizeof small, format, args);
    if (n >= static_cast<int>(sizeof small)) {
        text = static_cast<char *>(malloc(static_cast<size_t>(n) + 1));
        if (text) vsnprintf(text, static_cast<size_t>(n) + 1, format, again);
        else { text = small; n = sizeof small - 1; }
    }
    va_end(again);
    fwrite(text, 1, static_cast<size_t>(n), f);
    if (text != small) free(text);
    return n;
}
int vprintf(const char *format, va_list args) { return vfprintf(stdout, format, args); }
int fprintf(FILE *f, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int n = vfprintf(f, format, args);
    va_end(args);
    return n;
}
int printf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    int n = vfprintf(stdout, format, args);
    va_end(args);
    return n;
}

int remove(const char *path) {
    char full[256];
    int64_t r = full_path(full, path) ? delete_file(full) : -1;
    return r < 0 ? fail(r) : 0;
}
int rename(const char *from, const char *to) {
    char a[256], b[256];
    int64_t r = full_path(a, from) && full_path(b, to) ? move_file(a, b) : -1;
    return r < 0 ? fail(r) : 0;
}
int mkdir(const char *path, mode_t) {
    char full[256];
    int64_t r = full_path(full, path) ? make_folder(full) : -1;
    return r < 0 ? fail(r) : 0;
}
int chdir(const char *path) {
    char full[256];
    FileInfo info;
    if (!full_path(full, path) || strlen(full) > sizeof full - 2) return fail(-1);
    int64_t r = strcmp(full, "/") ? file_info(full, &info) : 0;
    if (r < 0) return fail(r);
    if (strcmp(full, "/") && !info.folder) return fail(-10);
    if (full[strlen(full) - 1] != '/') strcat(full, "/");
    strcpy(folder, full);
    return 0;
}

}
