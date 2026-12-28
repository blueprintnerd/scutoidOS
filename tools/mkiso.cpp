// Makes a bootable ISO: mkiso FILE LIMINE_FOLDER THING...
// Each THING is a file or folder to put at the top of the disc.
// Runs on your computer, not in scone. `make iso` uses it.
//
// The disc starts Limine three ways: as a CD on an old-style BIOS, as a CD on UEFI, and as a USB stick on UEFI,
// which needs the partition table in the first sector. For a USB stick on a BIOS, `limine bios-install` adds the rest.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

static constexpr size_t SECTOR = 2048;

// Fixed places on the disc. Folders and files come after them.
enum { VOLUME = 16, BOOT_RECORD, LAST_RECORD, CATALOG, FIRST_FREE };

struct Node {
    std::string name, id;               // the real name, and the plain capitals ISO 9660 wants
    bool folder = false;
    Bytes data;
    std::vector<std::unique_ptr<Node>> children;
    Node *parent = nullptr;
    uint32_t sector = 0, size = 0;
    uint16_t number = 0;                // folders are numbered from 1 in the path table
};

[[noreturn]] static void fail(const std::string &why) {
    fprintf(stderr, "mkiso: %s\n", why.c_str());
    exit(1);
}

static void little(Bytes &b, size_t at, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; i++) b[at + i] = static_cast<uint8_t>(value >> 8 * i);
}

static void big(Bytes &b, size_t at, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; i++) b[at + i] = static_cast<uint8_t>(value >> 8 * (bytes - 1 - i));
}

// ISO 9660 writes most numbers twice, once in each byte order.
static void both(Bytes &b, size_t at, uint32_t value, int bytes) {
    little(b, at, value, bytes);
    big(b, at + bytes, value, bytes);
}

static void text(Bytes &b, size_t at, const std::string &s, size_t width = 0) {
    for (size_t i = 0; i < std::max(width, s.size()); i++) b[at + i] = i < s.size() ? s[i] : ' ';
}

static uint32_t sectors(size_t bytes) { return static_cast<uint32_t>((bytes + SECTOR - 1) / SECTOR); }

static Bytes read(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) fail("can't read " + path.string());
    Bytes data((std::istreambuf_iterator<char>(in)), {});
    if (in.bad()) fail("can't read " + path.string());
    if (data.size() > 0xFFFFFFFF) fail(path.string() + " is too big for an ISO (4 GB)");
    return data;
}

// componentmall -> COMPONENTMALL.;1   At most 30 letters and one dot, and different from its neighbours.
static std::string plain_id(const std::string &name, bool folder, std::set<std::string> &taken) {
    size_t dot = folder ? std::string::npos : name.rfind('.');
    std::string stem, end;
    for (size_t i = 0; i < name.size(); i++) {
        if (i == dot) continue;
        char c = name[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        else if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9')) c = '_';
        (dot != std::string::npos && i > dot ? end : stem) += c;
    }
    end = end.substr(0, 8);
    stem = stem.substr(0, 30 - end.size());
    for (int n = 0;; n++) {
        std::string tail = n ? std::to_string(n) : "";
        std::string id = stem.substr(0, 30 - end.size() - tail.size()) + tail + (folder ? "" : "." + end + ";1");
        if (taken.insert(id).second) return id;
    }
}

static void add(Node &parent, const fs::path &path, std::set<std::string> &taken) {
    auto node = std::make_unique<Node>();
    node->name = path.filename().string();
    if (node->name.size() > 100) fail("the name " + node->name + " is too long");
    node->folder = fs::is_directory(path);
    node->id = plain_id(node->name, node->folder, taken);
    node->parent = &parent;
    if (node->folder) {
        std::set<std::string> inside;
        std::vector<fs::path> paths;
        for (auto &entry : fs::directory_iterator(path)) paths.push_back(entry.path());
        std::sort(paths.begin(), paths.end());
        for (auto &p : paths) add(*node, p, inside);
    } else {
        node->data = read(path);
        node->size = static_cast<uint32_t>(node->data.size());
    }
    parent.children.push_back(std::move(node));
}

// One line of a folder's listing. The part after the plain name is "Rock Ridge", which holds the real one.
static Bytes entry(const Node &node, const std::string &id, bool first_of_all, bool named, const tm &now) {
    Bytes b(33);
    both(b, 2, node.sector, 4);
    both(b, 10, node.size, 4);
    uint8_t when[] = {uint8_t(now.tm_year), uint8_t(now.tm_mon + 1), uint8_t(now.tm_mday),
                      uint8_t(now.tm_hour), uint8_t(now.tm_min), uint8_t(now.tm_sec), 0};
    memcpy(&b[18], when, 7);
    b[25] = node.folder ? 2 : 0;
    both(b, 28, 1, 2);
    b[32] = static_cast<uint8_t>(id.size());
    b.insert(b.end(), id.begin(), id.end());
    if (b.size() % 2) b.push_back(0);
    auto field = [&](const char *type, size_t size) {
        size_t at = b.size();
        b.resize(at + size);
        text(b, at, type);
        b[at + 2] = static_cast<uint8_t>(size);
        b[at + 3] = 1;
        return at + 4;
    };
    if (first_of_all) {
        size_t at = field("SP", 7);
        b[at] = 0xBE;
        b[at + 1] = 0xEF;
        at = field("ER", 18);
        b[at] = 10;
        b[at + 3] = 1;
        text(b, at + 4, "RRIP_1991A");
    }
    size_t at = field("PX", 36);
    both(b, at, node.folder ? 040555 : 0100555, 4);
    both(b, at + 8, 1, 4);
    if (named) text(b, field("NM", 5 + node.name.size()) + 1, node.name);
    if (b.size() % 2) b.push_back(0);
    b[0] = static_cast<uint8_t>(b.size());
    return b;
}

static Bytes listing(const Node &folder, const tm &now) {
    Bytes all;
    auto put = [&](const Bytes &e) {
        if (all.size() % SECTOR + e.size() > SECTOR) all.resize(sectors(all.size()) * SECTOR);     // never across sectors
        all.insert(all.end(), e.begin(), e.end());
    };
    put(entry(folder, std::string(1, '\0'), !folder.parent, false, now));
    put(entry(folder.parent ? *folder.parent : folder, "\1", false, false, now));
    for (auto &child : folder.children) put(entry(*child, child->id, false, true, now));
    all.resize(sectors(all.size()) * SECTOR);
    return all;
}

int main(int argc, char **argv) {
    if (argc < 4) fail("usage: mkiso FILE LIMINE_FOLDER THING...");
    fs::path limine = argv[2];
    Bytes bios = read(limine / "limine-bios-cd.bin"), uefi = read(limine / "limine-uefi-cd.bin");
    if (bios.size() < 64) fail("limine-bios-cd.bin is damaged");
    Node root;
    root.folder = true;
    std::set<std::string> taken;
    for (int i = 3; i < argc; i++) {
        if (!fs::exists(argv[i])) fail(std::string("there's no ") + argv[i]);
        add(root, argv[i], taken);
    }
    time_t seconds = time(nullptr);
    tm now = *gmtime(&seconds);

    // Every folder, parents before children, with each one's contents in order.
    std::vector<Node *> folders{&root}, files;
    for (size_t i = 0; i < folders.size(); i++) {
        Node *f = folders[i];
        f->number = static_cast<uint16_t>(i + 1);
        std::sort(f->children.begin(), f->children.end(), [](auto &a, auto &b) { return a->id < b->id; });
        for (auto &child : f->children) (child->folder ? folders : files).push_back(child.get());
    }
    if (folders.size() > 0xFFFF) fail("too many folders");

    // The list of folders, once in each byte order.
    size_t table_size = 0;
    for (Node *f : folders) {
        size_t n = f->parent ? f->id.size() : 1;
        table_size += 8 + n + n % 2;
    }

    // Decide where everything goes.
    uint64_t next = FIRST_FREE;
    auto place = [&](size_t bytes) { uint64_t at = next; next += sectors(bytes); return static_cast<uint32_t>(at); };
    uint32_t table_little = place(table_size), table_big = place(table_size);
    for (Node *f : folders) {
        f->size = static_cast<uint32_t>(listing(*f, now).size());
        f->sector = place(f->size);
    }
    uint32_t bios_at = place(bios.size()), uefi_at = place(uefi.size());
    for (Node *f : files) f->sector = place(f->size);
    if (next * SECTOR > 0xFFFFFFFF) fail("the files don't fit in 4 GB");

    Bytes disc(next * SECTOR);
    auto copy = [&](uint32_t sector, const Bytes &data) { std::copy(data.begin(), data.end(), disc.begin() + sector * SECTOR); };

    // The partition table, for when the disc is written to a USB stick: one partition, Limine's UEFI starter.
    size_t part = 446;
    disc[part + 4] = 0xEF;
    memset(&disc[part + 1], 0xFF, 3);
    memset(&disc[part + 5], 0xFF, 3);
    little(disc, part + 8, uefi_at * (SECTOR / 512), 4);
    little(disc, part + 12, sectors(uefi.size()) * (SECTOR / 512), 4);
    little(disc, 510, 0xAA55, 2);

    size_t v = VOLUME * SECTOR;
    text(disc, v, "\1CD001\1");
    text(disc, v + 8, "", 32);
    text(disc, v + 40, "SCONE", 32);
    both(disc, v + 80, static_cast<uint32_t>(next), 4);
    both(disc, v + 120, 1, 2);
    both(disc, v + 124, 1, 2);
    both(disc, v + 128, SECTOR, 2);
    both(disc, v + 132, static_cast<uint32_t>(table_size), 4);
    little(disc, v + 140, table_little, 4);
    big(disc, v + 148, table_big, 4);
    Bytes top = entry(root, std::string(1, '\0'), false, false, now);
    top.resize(34);
    top[0] = 34;
    std::copy(top.begin(), top.end(), disc.begin() + v + 156);
    text(disc, v + 190, "", 623);
    char date[32];
    strftime(date, sizeof date, "%Y%m%d%H%M%S00", &now);
    text(disc, v + 813, date);
    text(disc, v + 830, date);
    text(disc, v + 847, "0000000000000000");
    text(disc, v + 864, "0000000000000000");
    disc[v + 881] = 1;

    // "El Torito", which is how a computer finds what to start on a CD.
    size_t r = BOOT_RECORD * SECTOR, c = CATALOG * SECTOR;
    text(disc, r + 1, "CD001\1EL TORITO SPECIFICATION");
    little(disc, r + 71, CATALOG, 4);
    text(disc, LAST_RECORD * SECTOR, "\377CD001\1");
    disc[c] = 1;
    little(disc, c + 30, 0xAA55, 2);
    uint16_t sum = 0;
    for (size_t i = 0; i < 32; i += 2) sum = static_cast<uint16_t>(sum + disc[c + i] + disc[c + i + 1] * 256);
    little(disc, c + 28, static_cast<uint16_t>(-sum), 2);
    disc[c + 32] = 0x88;                                    // the BIOS one loads its first 2 KB, and that loads the rest
    little(disc, c + 38, 4, 2);
    little(disc, c + 40, bios_at, 4);
    disc[c + 64] = 0x91;
    disc[c + 65] = 0xEF;                                    // the UEFI one is a small disk with a program on it
    little(disc, c + 66, 1, 2);
    disc[c + 96] = 0x88;
    little(disc, c + 102, static_cast<uint32_t>(std::min<size_t>(uefi.size() / 512, 0xFFFF)), 2);
    little(disc, c + 104, uefi_at, 4);

    // Limine's BIOS starter is told where it is.
    uint32_t check = 0;
    Bytes padded = bios;
    padded.resize((bios.size() + 3) / 4 * 4);
    for (size_t i = 64; i < padded.size(); i += 4)
        check += padded[i] | padded[i + 1] << 8 | padded[i + 2] << 16 | uint32_t(padded[i + 3]) << 24;
    little(bios, 8, VOLUME, 4);
    little(bios, 12, bios_at, 4);
    little(bios, 16, static_cast<uint32_t>(bios.size()), 4);
    little(bios, 20, check, 4);
    memset(&bios[24], 0, 40);
    copy(bios_at, bios);
    copy(uefi_at, uefi);

    Bytes small(table_size), large(table_size);
    size_t at = 0;
    for (Node *f : folders) {
        std::string id = f->parent ? f->id : std::string(1, '\0');
        uint16_t parent = f->parent ? f->parent->number : 1;
        small[at] = large[at] = static_cast<uint8_t>(id.size());
        little(small, at + 2, f->sector, 4);
        big(large, at + 2, f->sector, 4);
        little(small, at + 6, parent, 2);
        big(large, at + 6, parent, 2);
        text(small, at + 8, id);
        text(large, at + 8, id);
        at += 8 + id.size() + id.size() % 2;
    }
    copy(table_little, small);
    copy(table_big, large);
    for (Node *f : folders) copy(f->sector, listing(*f, now));
    for (Node *f : files) copy(f->sector, f->data);

    FILE *out = fopen(argv[1], "wb");
    if (!out) { perror(argv[1]); return 1; }
    bool ok = fwrite(disc.data(), 1, disc.size(), out) == disc.size();
    if (fclose(out) || !ok) fail(std::string("couldn't write ") + argv[1]);
}
