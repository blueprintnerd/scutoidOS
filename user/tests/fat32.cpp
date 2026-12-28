// Does random things to a FAT32 disk, and checks each result against an ordinary
// std::map doing the same: fat32 IMAGE [STEPS] [SEED]. Saves the disk afterwards, so
// that other tools can check it too. With `damage` as a fourth argument, it
// scribbles on the disk instead, and only checks that nothing crashes or hangs.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "../servers/fat32/fat32.h"

static std::vector<char> disk;
static uint64_t transfers;

bool block_read(uint64_t s, uint32_t n, void *to) {
    transfers++;
    if (n > BLOCK_MAX || (s + n) * SECTOR > disk.size()) return false;
    memcpy(to, &disk[s * SECTOR], n * SECTOR);
    return true;
}
bool block_write(uint64_t s, uint32_t n, const void *from) {
    transfers++;
    if (n > BLOCK_MAX || (s + n) * SECTOR > disk.size()) return false;
    memcpy(&disk[s * SECTOR], from, n * SECTOR);
    return true;
}
bool block_flush() { return true; }
int64_t fat_clock() { return 1798243200; }
void *kmalloc(size_t n) { return malloc(n); }
void kfree(void *p) { free(p); }

struct Node { bool folder; std::string data, shown; };      // shown: with its capitals
static std::map<std::string, Node> model;                   // by path in small letters

static std::string lower(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32); return s; }
static std::string above(const std::string &p) { return p.substr(0, p.rfind('/')); }
static std::string leaf(const std::string &p) { return p.substr(p.rfind('/') + 1); }
static bool is_folder(const std::string &p) { return p.empty() || (model.count(p) && model[p].folder); }
static bool has_children(const std::string &p) {
    auto i = model.lower_bound(p + "/");
    return i != model.end() && i->first.compare(0, p.size() + 1, p + "/") == 0;
}
[[noreturn]] static void fail(const char *what, const std::string &path, int64_t got, int64_t want) {
    printf("FAIL %s %s: got %ld, wanted %ld\n", what, path.c_str(), long(got), long(want));
    exit(1);
}
static void expect(const char *what, const std::string &path, int64_t got, int64_t want) { if (got != want) fail(what, path, got, want); }

static void compare_folder(const std::string &path) {
    std::map<std::string, std::string> seen;
    int64_t at = 0, r;
    FatItem f;
    while ((r = fat_next(path.empty() ? "/" : path.c_str(), &at, &f)) > 0) {
        std::string p = path + "/" + lower(f.name);
        if (!model.count(p) || seen.count(p)) fail("listed a stray", p, 0, 0);
        seen[p] = f.name;
        Node &n = model[p];
        if (n.shown != f.name) fail("wrong capitals", f.name, 0, 0);
        expect("folder?", p, f.folder, n.folder);
        expect("size", p, int64_t(f.size), int64_t(n.data.size()));
        if (n.folder) { compare_folder(p); continue; }
        std::string got(n.data.size() + 10, 0);
        expect("read", p, fat_read(p.c_str(), 0, &got[0], got.size()), int64_t(n.data.size()));
        got.resize(n.data.size());
        if (got != n.data) fail("wrong contents", p, 0, 0);
    }
    expect("list", path, r, 0);
    size_t children = 0;
    for (auto &m : model) children += above(m.first) == path;
    expect("how many in", path, int64_t(seen.size()), int64_t(children));
}

int main(int argc, char **argv) {
    std::ifstream in(argv[1], std::ios::binary | std::ios::ate);
    disk.resize(size_t(in.tellg()));
    in.seekg(0);
    in.read(disk.data(), std::streamsize(disk.size()));
    int steps = argc > 2 ? atoi(argv[2]) : 3000;
    std::mt19937 rng(argc > 3 ? unsigned(atoi(argv[3])) : 1);
    auto pick = [&](int n) { return int(rng() % unsigned(n)); };
    bool damage = argc > 4;
    // An empty one is formatted first, like `format` does.
    uint64_t start = 0, sectors = disk.size() / SECTOR;
    if (std::all_of(disk.begin(), disk.end(), [](char c) { return !c; })) {
        if (int64_t r = fat_format(sectors)) fail("format", argv[1], r, 0);
        start = FAT_START;
    }
    if (int64_t r = fat_mount(start, sectors - start)) fail("mount", argv[1], r, 0);

    static const char *names[] = {"A.TXT", "readme.txt", "calculator.py", "My Photos", "a rather long name to need several pieces.jpeg",
        "a rather long name to need several others.jpeg", "x", "noext", ".hidden", "two.dots.tar", "caf\xC3\xA9.txt", "[odd]+name.c", "A RATH~1.JPE",
        "folder", "MIXED case.Txt", "thirteenchars"};
    auto random_path = [&] {
        std::string p;
        // Usually start from somewhere that exists.
        if (!model.empty() && pick(4)) { auto i = model.begin(); std::advance(i, pick(int(model.size()))); p = i->first; if (!i->second.folder) p = above(p); }
        if (std::count(p.begin(), p.end(), '/') > 4) p.clear();
        std::string name = names[pick(16)];
        if (pick(3) == 0) name += std::to_string(pick(60));
        return p + "/" + name;
    };
    auto forget = [&](std::vector<char> &buffer, size_t n) { buffer.resize(n + 1); for (char &c : buffer) c = char(rng()); };

    for (int step = 0; step < steps; step++) {
        std::string shown = random_path(), p = lower(shown);
        bool exists = model.count(p), parent = is_folder(above(p)), folder = exists && model[p].folder;
        if (damage) {
            if (pick(3) == 0) {
                // Mostly the parts that matter: the FAT and the start of the data.
                size_t area = pick(2) ? 40 * SECTOR : 1200 * SECTOR, where = 32 * SECTOR + rng() % area;
                if (pick(2)) where = (32 + 2 * 1000) * SECTOR + rng() % (200 * SECTOR);
                for (int i = pick(8); i >= 0; i--) disk[where + size_t(i)] = char(rng());
            }
            if (pick(5) == 0) fat_mount(start, sectors - start);
        }
        // A name that is really another file's short one is hard to predict: ask.
        FatItem f;
        int64_t r = fat_info(p.c_str(), &f);
        if (!damage && !exists && r == 0) continue;
        std::vector<char> data;
        switch (pick(10)) {
        case 0: case 1: case 2: {
            size_t n = size_t(pick(4) ? pick(3000) : pick(150000));
            forget(data, n);
            bool replace = pick(2);
            r = fat_write(shown.c_str(), replace ? 0 : FAT_APPEND, data.data(), n, replace);
            if (damage) break;
            expect("write", p, r, !parent ? E_NOT_FOUND : folder ? E_IS_FOLDER : int64_t(n));
            if (r < 0) break;
            if (!exists) model[p] = {false, "", leaf(shown)};
            if (replace) model[p].data.clear();
            model[p].data.append(data.data(), n);
            break;
        }
        case 3: case 4: {      // in the middle
            if (damage || (exists && !folder)) {
                size_t size = exists ? model[p].data.size() : 1000, at = size_t(pick(int(size) + 1)), n = size_t(pick(5000));
                forget(data, n);
                r = fat_write(p.c_str(), int64_t(at), data.data(), n, false);
                if (damage) break;
                expect("write inside", p, r, int64_t(n));
                std::string &d = model[p].data;
                if (d.size() < at + n) d.resize(at + n);
                memcpy(&d[at], data.data(), n);
                std::string got(n + 1, 0);
                expect("read inside", p, fat_read(p.c_str(), int64_t(at), &got[0], n), int64_t(n));
                if (memcmp(got.data(), data.data(), n)) fail("wrong inside", p, 0, 0);
                expect("write past the end", p, fat_write(p.c_str(), int64_t(d.size()) + 1, "x", 1, false), E_INVALID);
            }
            break;
        }
        case 5: case 6:
            r = fat_make_folder(shown.c_str());
            if (damage) break;
            expect("make folder", p, r, !parent ? E_NOT_FOUND : exists ? int64_t{E_EXISTS} : 0);
            if (!r) model[p] = {true, "", leaf(shown)};
            break;
        case 7:
            r = fat_delete(p.c_str());
            if (damage) break;
            expect("delete", p, r, !exists ? E_NOT_FOUND : has_children(p) ? int64_t{E_NOT_EMPTY} : 0);
            if (!r) model.erase(p);
            break;
        case 8: {
            std::string to_shown = pick(6) ? random_path() : above(p) + "/" + leaf(shown), to = lower(to_shown);
            FatItem g;
            if (!damage && !model.count(to) && fat_info(to.c_str(), &g) == 0) break;
            r = fat_move(p.c_str(), to_shown.c_str());
            if (damage) break;
            int64_t want = !exists ? E_NOT_FOUND : folder && to.compare(0, p.size() + 1, p + "/") == 0 ? E_INVALID
                : model.count(to) && to != p ? E_EXISTS : !is_folder(above(to)) ? int64_t{E_NOT_FOUND} : 0;
            expect("move", p + " -> " + to, r, want);
            if (r) break;
            std::map<std::string, Node> moved;
            for (auto i = model.begin(); i != model.end();) {
                if (i->first == p || i->first.compare(0, p.size() + 1, p + "/") == 0) {
                    moved[to + i->first.substr(p.size())] = i->second;
                    i = model.erase(i);
                } else ++i;
            }
            moved[to].shown = leaf(to_shown);
            model.insert(moved.begin(), moved.end());
            break;
        }
        default:
            if (damage) { int64_t at = 0; for (int i = 0; i < 70000 && fat_next(p.c_str(), &at, &f) > 0; i++) {} data.resize(100000); fat_read(p.c_str(), pick(5000), data.data(), data.size()); }
            else expect("info", p, r, exists ? 0 : int64_t{E_NOT_FOUND});
        }
        if (!damage && step % 500 == 499) {
            expect("mount again", "", fat_mount(start, sectors - start), 0);     // nothing may live only in memory
            compare_folder("");
        }
    }
    if (damage) { printf("survived\n"); return 0; }
    compare_folder("");

    // A full disk: nothing breaks, and the space all comes back.
    uint64_t total, before, after;
    fat_space(&total, &before);
    std::vector<char> big(1 << 20, 'z');
    int64_t r;
    while ((r = fat_write("/big", FAT_APPEND, big.data(), big.size(), false)) > 0) {}
    expect("filling up", "/big", r, E_FULL);
    while ((r = fat_write("/big", FAT_APPEND, big.data(), 512, false)) > 0) {}
    expect("filling up", "/big", r, E_FULL);
    if (model.count("/big") == 0) {
        expect("folder on a full disk", "", fat_make_folder("/zz"), E_FULL);
        expect("delete", "/big", fat_delete("/big"), 0);
        fat_space(&total, &after);
        if (after != before) fail("space lost", "/big", int64_t(after), int64_t(before));
    }
    for (const char *bad : {"/a:b", "/a*", "/end.", "/end ", "/..", "/\xFF"}) expect("bad name", bad, fat_write(bad, 0, "", 0, false), E_BAD_NAME);
    expect("root", "/", fat_delete("/"), E_DENIED);
    compare_folder("");
    std::ofstream out(argv[1], std::ios::binary);
    out.write(disk.data(), std::streamsize(disk.size()));
    printf("ok   fat32: %d steps, %zu files and folders left, %lu disk transfers\n", steps, model.size(), transfers);
}
