#pragma once
#include <stddef.h>
#include <stdint.h>
#include "abi.h"

// The FAT32 format itself. It knows nothing about messages or hardware, so the
// tests can run it on Linux with a file for a disk (user/tests/fat32.cpp).
//
// Paths look like /photos/cat.png. Capital letters don't matter when looking
// something up. Functions return 0 or a count, or a negative Error from abi.h.

struct FatItem {
    char name[256];
    uint64_t size;
    bool folder;
    int64_t modified;           // seconds since 1970
};

constexpr int64_t FAT_APPEND = -1;

// `start` is the first sector of the volume. It's only opened if it's FAT32 and
// is labelled SCONE, so that a real computer's other disks are left alone.
int64_t fat_mount(uint64_t start, uint64_t sectors);
// Makes an empty volume labelled SCONE, on the whole of an empty disk. It has a
// partition table too, as other systems expect one. fat_mount(FAT_START, ...) opens it.
constexpr uint64_t FAT_START = 2048;
int64_t fat_format(uint64_t disk_sectors);
int64_t fat_info(const char *path, FatItem *out);
// Goes through a folder. Start with *position at 0. Returns 1, or 0 at the end.
int64_t fat_next(const char *path, int64_t *position, FatItem *out);
int64_t fat_read(const char *path, int64_t offset, void *to, size_t n);
// Makes the file if need be. `replace` throws away what was in it first.
int64_t fat_write(const char *path, int64_t offset, const void *from, size_t n, bool replace);
int64_t fat_make_folder(const char *path);
int64_t fat_delete(const char *path);           // a file or an empty folder
int64_t fat_move(const char *from, const char *to);
void fat_space(uint64_t *total, uint64_t *available);

// ---- provided by whoever uses it ----
constexpr uint32_t SECTOR = 512, BLOCK_MAX = 128;      // the most sectors in one go
bool block_read(uint64_t sector, uint32_t count, void *to);
bool block_write(uint64_t sector, uint32_t count, const void *from);
bool block_flush();
int64_t fat_clock();                            // seconds since 1970, or 0
void *kmalloc(size_t size);
void kfree(void *p);
