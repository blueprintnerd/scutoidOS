#include "fat32.h"
#include "klib.h"

// How FAT32 works. The disk is divided into clusters of a few sectors each. A
// table, the FAT, has one number per cluster: 0 if it's free, otherwise which
// cluster comes next in the same file. A folder is a file full of 32-byte entries,
// each with a short name (8.3 letters), a size and a first cluster. A longer name
// is kept in extra entries just before it, 13 letters in each.
//
// Things are written in an order that survives being switched off halfway: first
// the data, then the FAT, then the entry that points at it. The worst that can
// happen is some space being marked as used when it isn't. 

namespace {

constexpr uint32_t MASK = 0x0FFFFFFF, LAST = 0x0FFFFFFF;    // the top 4 bits of a FAT entry aren't ours
constexpr uint32_t MAX_ENTRIES = 65536;                     // in one folder
enum : uint8_t { READ_ONLY = 1, LABEL = 8, FOLDER = 16, ARCHIVE = 32, LONG_NAME = 15, DELETED = 0xE5 };

struct {
    uint64_t start, first_fat, first_data;      // sectors
    uint32_t fat_sectors, fats, per_cluster;    // sectors in a cluster
    uint32_t clusters;                          // one more than the highest number
    uint32_t root, info_sector;
    uint32_t available, hint;                   // free clusters, and where to look for one
    uint32_t *fat;                              // the whole table
    uint8_t *dirty;                             // which of its sectors to write back
} v;

uint16_t get16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t get32(const uint8_t *p) { return get16(p) | static_cast<uint32_t>(get16(p + 2)) << 16; }
void put16(uint8_t *p, uint32_t n) { p[0] = static_cast<uint8_t>(n); p[1] = static_cast<uint8_t>(n >> 8); }
void put32(uint8_t *p, uint32_t n) { put16(p, n); put16(p + 2, n >> 16); }

uint32_t cluster_bytes() { return v.per_cluster * SECTOR; }
uint64_t sector_of(uint32_t cluster) { return v.first_data + uint64_t{cluster - 2} * v.per_cluster; }
bool valid(uint32_t cluster) { return cluster >= 2 && cluster < v.clusters; }

// ---- a cache of folder sectors. Writes go straight to the disk as well. ----

struct Cached { uint64_t sector; uint8_t data[SECTOR]; };      // sector 0: empty
Cached cache[128];

uint8_t *cached(uint64_t sector) {
    Cached &c = cache[sector % 128];
    if (c.sector != sector) {
        c.sector = 0;
        if (!block_read(sector, 1, c.data)) return nullptr;
        c.sector = sector;
    }
    return c.data;
}

bool write_cached(uint64_t sector, uint32_t offset, const void *from, uint32_t n) {
    uint8_t *data = cached(sector);
    if (!data) return false;
    memcpy(data + offset, from, n);
    return block_write(sector, 1, data);
}

// For everything that doesn't go through the cache.
bool write_sectors(uint64_t sector, uint32_t count, const void *from) {
    for (Cached &c : cache) if (c.sector >= sector && c.sector < sector + count) c.sector = 0;
    return block_write(sector, count, from);
}

bool clear_cluster(uint32_t cluster) {
    static const uint8_t zeros[8 * SECTOR] = {};
    for (uint32_t i = 0; i < v.per_cluster;) {
        uint32_t n = v.per_cluster - i < 8 ? v.per_cluster - i : 8;
        if (!write_sectors(sector_of(cluster) + i, n, zeros)) return false;
        i += n;
    }
    return true;
}

// ---- the FAT ----

uint32_t after(uint32_t cluster) {      // 0 at the end
    uint32_t n = v.fat[cluster] & MASK;
    return valid(n) ? n : 0;
}

void set_fat(uint32_t cluster, uint32_t value) {
    v.fat[cluster] = (v.fat[cluster] & ~MASK) | value;
    v.dirty[cluster / 128] = 1;
}

uint32_t allocate() {                   // 0 when the disk is full
    if (!v.available) return 0;
    for (uint32_t i = 0; i < v.clusters; i++) {
        uint32_t c = v.hint + i;
        if (c >= v.clusters) c -= v.clusters - 2;
        if (!valid(c) || v.fat[c] & MASK) continue;
        set_fat(c, LAST);
        v.available--;
        v.hint = c + 1 < v.clusters ? c + 1 : 2;
        return c;
    }
    return 0;
}

void free_chain(uint32_t cluster) {
    while (valid(cluster) && v.fat[cluster] & MASK) {   // so a damaged chain that loops still ends
        uint32_t next = after(cluster);
        set_fat(cluster, 0);
        v.available++;
        cluster = next;
    }
}

bool save_fat() {
    bool changed = false;
    for (uint32_t i = 0; i < v.fat_sectors;) {
        if (!v.dirty[i]) { i++; continue; }
        uint32_t n = 0;
        while (n < BLOCK_MAX && i + n < v.fat_sectors && v.dirty[i + n]) v.dirty[i + n++] = 0;
        for (uint32_t copy = 0; copy < v.fats; copy++)
            if (!block_write(v.first_fat + uint64_t{copy} * v.fat_sectors + i, n, v.fat + i * 128)) return false;
        i += n;
        changed = true;
    }
    if (!changed || !v.info_sector) return true;
    // How much is free, for systems that would rather not count.
    uint8_t *info = cached(v.start + v.info_sector);
    if (!info) return false;
    if (get32(info) != 0x41615252 || get32(info + 484) != 0x61417272) return true;
    uint8_t numbers[8];
    put32(numbers, v.available);
    put32(numbers + 4, v.hint);
    return write_cached(v.start + v.info_sector, 488, numbers, sizeof numbers);
}

// ---- dates ----

void put_date(uint8_t *time_and_date) {
    int64_t now = fat_clock(), days = now / 86400, seconds = now % 86400;
    if (days < 3652) { put16(time_and_date, 0); put16(time_and_date + 2, 1 << 5 | 1); return; }     // FAT starts in 1980
    int64_t z = days + 719468, era = z / 146097, doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153, day = doy - (153 * mp + 2) / 5 + 1, month = mp < 10 ? mp + 3 : mp - 9;
    int64_t year = yoe + era * 400 + (month <= 2);
    put16(time_and_date, static_cast<uint32_t>(seconds / 3600 << 11 | seconds / 60 % 60 << 5 | seconds % 60 / 2));
    put16(time_and_date + 2, static_cast<uint32_t>((year - 1980) << 9 | month << 5 | day));
}

int64_t read_date(const uint8_t *time_and_date) {
    int64_t t = get16(time_and_date), d = get16(time_and_date + 2);
    int64_t year = (d >> 9) + 1980, month = d >> 5 & 15, day = d & 31;
    if (!month || month > 12 || !day) return 0;
    year -= month <= 2;
    int64_t era = year / 400, yoe = year - era * 400, doy = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + (t >> 11) * 3600 + (t >> 5 & 63) * 60 + (t & 31) * 2;
}

// ---- names ----

bool is_one_of(const char *set, char c) {
    while (*set) if (*set++ == c) return true;
    return false;
}

// The disk has UTF-16, everything else has UTF-8. Returns the length, or -1 if
// it isn't a name that a file can have.
int to_utf16(const char *name, uint16_t *out) {
    int n = 0;
    for (auto *s = reinterpret_cast<const uint8_t *>(name); *s; s++) {
        uint32_t c = *s;
        if (c < 32 || c == 127 || is_one_of("\"*/:<>?\\|", static_cast<char>(c))) return -1;
        if (c >= 0x80) {
            int more = c >> 5 == 6 ? 1 : c >> 4 == 14 ? 2 : -1;
            if (more < 0) return -1;
            c &= more == 1 ? 31 : 15;
            while (more--) {
                if ((*++s & 0xC0) != 0x80) return -1;
                c = c << 6 | (*s & 63);
            }
            if (c < 0x80) return -1;
        }
        if (n == 255) return -1;
        out[n++] = static_cast<uint16_t>(c);
    }
    if (!n || out[n - 1] == '.' || out[n - 1] == ' ') return -1;        // this includes . and ..
    return n;
}

bool to_utf8(const uint16_t *units, int n, char *out) {        // false if it doesn't fit
    int at = 0;
    for (int i = 0; i < n && units[i]; i++) {
        uint32_t c = units[i];
        if (at + 3 >= 256) return false;
        if (c < 0x80) out[at++] = static_cast<char>(c);
        else if (c < 0x800) { out[at++] = static_cast<char>(0xC0 | c >> 6); out[at++] = static_cast<char>(0x80 | (c & 63)); }
        else {
            out[at++] = static_cast<char>(0xE0 | c >> 12);
            out[at++] = static_cast<char>(0x80 | (c >> 6 & 63));
            out[at++] = static_cast<char>(0x80 | (c & 63));
        }
    }
    out[at] = '\0';
    return at > 0;
}

char upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; }
bool same_name(const char *a, const char *b) {
    while (*a && upper(*a) == upper(*b)) { a++; b++; }
    return !*a && !*b;
}

uint8_t checksum(const uint8_t *short_name) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) sum = static_cast<uint8_t>((sum << 7 | sum >> 1) + short_name[i]);
    return sum;
}

void short_to_text(const uint8_t *e, char *out) {
    int n = 0;
    for (int i = 0; i < 11; i++) {
        if (i == 8 && e[8] != ' ') out[n++] = '.';
        if (e[i] == ' ') continue;
        char c = static_cast<char>(e[i]);
        // Windows notes here when a short name was all in small letters.
        if (e[12] & (i < 8 ? 8 : 16) && c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        out[n++] = e[i] < 0x80 ? c : '_';
    }
    out[n] = '\0';
}

// ---- folders ----

// A place in a folder.
struct Walk {
    uint32_t cluster;           // 0 past the end
    uint32_t index = 0;         // which entry

    uint64_t sector() const { return cluster ? sector_of(cluster) + index / 16 % v.per_cluster : 0; }
    uint32_t offset() const { return index % 16 * 32; }
    void next() {
        index++;
        if (cluster && index % (v.per_cluster * 16) == 0) cluster = index < MAX_ENTRIES ? after(cluster) : 0;
    }
};

struct Item {
    char name[256], alias[13];      // alias: its short name
    uint8_t entry[32];
    bool root;
    uint32_t first, count;          // which entries of its folder it takes up
    uint64_t sector;                // where the last of them, the real one, is
    uint32_t offset;

    bool folder() const { return entry[11] & FOLDER; }
    uint32_t size() const { return get32(entry + 28); }
    uint32_t cluster() const { return static_cast<uint32_t>(get16(entry + 20)) << 16 | get16(entry + 26); }
    void set_cluster(uint32_t c) { put16(entry + 20, c >> 16); put16(entry + 26, c); }
};

// Reads the next file or folder. 1, or 0 at the end.
int64_t read_item(Walk &w, Item *it) {
    uint16_t units[260];
    int waiting = 0;                // how many pieces of the long name are still to come
    bool whole = false;
    uint8_t sum = 0;
    uint32_t start = 0;
    for (;;) {
        uint64_t sector = w.sector();
        if (!sector) return 0;
        const uint8_t *data = cached(sector);
        if (!data) return E_DISK;
        uint8_t *e = it->entry;
        memcpy(e, data + w.offset(), 32);
        if (!e[0]) return 0;
        uint32_t index = w.index, offset = w.offset();
        w.next();
        if (e[0] == DELETED) { waiting = 0; whole = false; continue; }
        if ((e[11] & 63) == LONG_NAME) {
            int number = e[0] & 31;
            whole = false;
            if (e[0] & 64) {        // the end of the name comes first
                waiting = number >= 1 && number <= 20 ? number : 0;
                sum = e[13];
                start = index;
                memset(units, 0, sizeof units);
            }
            if (!waiting || number != waiting || e[13] != sum) { waiting = 0; continue; }
            waiting--;
            static const uint8_t places[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
            for (int i = 0; i < 13; i++) units[waiting * 13 + i] = get16(e + places[i]);
            whole = !waiting;
            continue;
        }
        if (e[11] & LABEL || e[0] == '.') { waiting = 0; whole = false; continue; }
        if (e[0] == 5) e[0] = DELETED;      // a letter that would look like a deleted file
        short_to_text(e, it->alias);
        bool has_long = whole && sum == checksum(e) && to_utf8(units, 260, it->name);
        if (!has_long) { memcpy(it->name, it->alias, sizeof it->alias); start = index; }
        it->root = false;
        it->first = start;
        it->count = index - start + 1;
        it->sector = sector;
        it->offset = offset;
        return 1;
    }
}

// Splits off the next part of a path. False at the end, or (with *bad) if it's too long.
bool next_part(const char *&path, char *part, bool *bad) {
    while (*path == '/') path++;
    size_t n = 0;
    for (; *path && *path != '/'; path++) {
        if (n == 255) { *bad = true; return false; }
        part[n++] = *path;
    }
    if (n) part[n] = '\0';       // at the end, the last part stays
    return n;
}

// Finds something. If only the last part of the path doesn't exist, returns
// E_NOT_FOUND with *parent as the folder it would be in and `leaf` as its name.
// `avoid` is a folder that the path may not go through.
int64_t find(const char *path, Item *it, uint32_t *parent, char *leaf, uint32_t avoid = 0) {
    *parent = 0;
    leaf[0] = '\0';
    memset(static_cast<void *>(it), 0, sizeof *it);
    it->root = true;
    it->name[0] = '/';
    it->entry[11] = FOLDER;
    it->set_cluster(v.root);
    bool bad = false;
    while (next_part(path, leaf, &bad)) {
        if (!it->folder()) { *parent = 0; return E_NOT_FOUND; }
        uint32_t inside = it->cluster();
        if (!valid(inside)) return E_DISK;
        if (avoid && inside == avoid) return E_INVALID;
        *parent = inside;
        Walk w = {inside};
        int64_t r;
        while ((r = read_item(w, it)) > 0) if (same_name(it->name, leaf) || same_name(it->alias, leaf)) break;
        if (r < 0) return r;
        if (!r) {
            while (*path == '/') path++;
            if (*path) *parent = 0;
            return E_NOT_FOUND;
        }
    }
    return bad ? int64_t{E_BAD_NAME} : 0;
}

bool save_entry(Item *it) { return write_cached(it->sector, it->offset, it->entry, 32); }

int short_name_taken(uint32_t folder, const uint8_t *name) {       // -1: the disk failed
    for (Walk w = {folder}; uint64_t sector = w.sector(); w.next()) {
        const uint8_t *data = cached(sector);
        if (!data) return -1;
        const uint8_t *e = data + w.offset();
        if (!e[0]) return 0;
        if (e[0] != DELETED && !(e[11] & LABEL) && !memcmp(e, name, 11)) return 1;
    }
    return 0;
}

// Makes up the 8.3 name. *exact: it says everything, so there's no need for a long one.
int64_t make_short_name(uint32_t folder, const char *name, uint8_t *out, bool *exact) {
    memset(out, ' ', 11);
    const char *dot = nullptr;
    for (const char *s = name; *s; s++) if (*s == '.' && s != name) dot = s;
    bool fits = true;
    *exact = true;
    int n = 0;
    for (const char *s = name; *s; s++) {
        if (s == dot) { n = 8; continue; }
        char c = upper(*s);
        if (c != *s) *exact = false;
        if (c == '.' || c == ' ') { fits = false; continue; }
        if (static_cast<uint8_t>(c) >= 0x80 || is_one_of("+,;=[]", c)) { fits = false; c = '_'; }
        if (n >= (dot && s > dot ? 11 : 8)) { fits = false; continue; }
        out[n++] = static_cast<uint8_t>(c);
    }
    int taken = fits ? short_name_taken(folder, out) : 1;
    if (taken < 0) return E_DISK;
    if (!taken) return 0;
    *exact = false;

    // LONGNAME.TXT becomes LONGNA~1.TXT, then ~2... After a few of those, use a
    // jumble made from the whole name, so a big folder doesn't take forever.
    int base = 0;
    while (base < 6 && out[base] != ' ') base++;
    for (uint32_t i = 1; i < 2000; i++) {
        int at = base;
        if (i > 4) {
            uint32_t hash = 2166136261u + i;
            for (const char *s = name; *s; s++) hash = (hash ^ static_cast<uint8_t>(*s)) * 16777619u;
            if (at > 2) at = 2;
            for (int k = 0; k < 4; k++) out[at++] = static_cast<uint8_t>("0123456789ABCDEF"[hash >> (k * 4) & 15]);
        }
        out[at++] = '~';
        out[at++] = static_cast<uint8_t>(i > 4 ? '1' : '0' + i);
        while (at < 8) out[at++] = ' ';
        taken = short_name_taken(folder, out);
        if (taken < 0) return E_DISK;
        if (!taken) return 0;
    }
    return E_FULL;
}

// Puts something in a folder. `entry` has everything but the name.
int64_t add_entry(uint32_t folder, const char *name, uint8_t *entry) {
    uint16_t units[260];
    int length = to_utf16(name, units);
    if (length < 0) return E_BAD_NAME;
    bool exact;
    if (int64_t r = make_short_name(folder, name, entry, &exact)) return r;
    int pieces = exact ? 0 : (length + 12) / 13;
    entry[12] = 0;

    // Find enough unused entries in a row, making the folder bigger if need be.
    Walk w = {folder}, start = w;
    uint32_t last = folder;
    bool ended = false;             // past here is unused, whatever it says
    for (int run = 0; run < pieces + 1;) {
        uint64_t sector = w.sector();
        if (!sector) {
            uint32_t fresh = w.index < MAX_ENTRIES ? allocate() : 0;
            if (!fresh) return save_fat() ? E_FULL : E_DISK;
            set_fat(last, fresh);
            if (!clear_cluster(fresh) || !save_fat()) return E_DISK;
            w.cluster = fresh;
            continue;
        }
        last = w.cluster;
        const uint8_t *data = cached(sector);
        if (!data) return E_DISK;
        uint8_t first = data[w.offset()];
        if (!first) ended = true;
        if (!ended && first != DELETED) run = 0;
        else if (!run++) start = w;
        w.next();
    }
    // Move the end marker first, if we're about to write over it.
    if (ended && w.sector()) {
        const uint8_t *data = cached(w.sector());
        uint8_t zero = 0;
        if (!data || (data[w.offset()] && !write_cached(w.sector(), w.offset(), &zero, 1))) return E_DISK;
    }

    units[length] = 0;
    for (int i = length + 1; i < pieces * 13; i++) units[i] = 0xFFFF;
    for (int piece = pieces; piece > 0; piece--, start.next()) {
        uint8_t e[32] = {};
        e[0] = static_cast<uint8_t>(piece | (piece == pieces ? 64 : 0));
        e[11] = LONG_NAME;
        e[13] = checksum(entry);
        static const uint8_t places[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
        for (int i = 0; i < 13; i++) put16(e + places[i], units[(piece - 1) * 13 + i]);
        if (!write_cached(start.sector(), start.offset(), e, 32)) return E_DISK;
    }
    return write_cached(start.sector(), start.offset(), entry, 32) ? 0 : int64_t{E_DISK};
}

int64_t remove_entry(uint32_t folder, const Item *it) {
    // The real entry first. Pieces of a long name with nothing after them are ignored.
    uint8_t deleted = DELETED;
    if (!write_cached(it->sector, it->offset, &deleted, 1)) return E_DISK;
    Walk w = {folder};
    while (w.index < it->first) w.next();
    for (uint32_t i = 0; i + 1 < it->count; i++, w.next())
        if (!write_cached(w.sector(), w.offset(), &deleted, 1)) return E_DISK;
    return 0;
}

void describe(const Item &it, FatItem *out) {
    memcpy(out->name, it.name, sizeof out->name);
    out->folder = it.folder();
    out->size = out->folder ? 0 : it.size();
    out->modified = read_date(it.entry + 22);
}

// Reads or writes part of a chain of clusters.
bool transfer(uint32_t cluster, uint64_t offset, uint8_t *data, size_t n, bool writing) {
    static uint8_t part[SECTOR];
    for (uint64_t skip = offset / cluster_bytes(); skip && cluster; skip--) cluster = after(cluster);
    uint32_t at = static_cast<uint32_t>(offset % cluster_bytes());
    while (n) {
        if (!valid(cluster)) return false;
        uint64_t sector = sector_of(cluster) + at / SECTOR;
        uint32_t inside = at % SECTOR, done;
        if (inside || n < SECTOR) {
            done = SECTOR - inside < n ? SECTOR - inside : static_cast<uint32_t>(n);
            if (!block_read(sector, 1, part)) return false;
            if (writing) {
                memcpy(part + inside, data, done);
                if (!write_sectors(sector, 1, part)) return false;
            } else memcpy(data, part + inside, done);
        } else {
            // As many whole sectors as there are in a row.
            uint32_t count = v.per_cluster - at / SECTOR;
            for (uint32_t c = cluster; count < BLOCK_MAX && count * uint64_t{SECTOR} < n && after(c) == c + 1; c++) count += v.per_cluster;
            if (count > BLOCK_MAX) count = BLOCK_MAX;
            if (count > n / SECTOR) count = static_cast<uint32_t>(n / SECTOR);
            if (writing ? !write_sectors(sector, count, data) : !block_read(sector, count, data)) return false;
            done = count * SECTOR;
        }
        data += done;
        n -= done;
        at += done;
        for (; at >= cluster_bytes(); at -= cluster_bytes()) if (cluster) cluster = after(cluster);
    }
    return true;
}

// Makes a file have at least `want` clusters. If they don't all fit, none are added.
bool grow(Item *it, uint64_t want) {
    uint32_t last = 0;
    uint64_t have = 0;
    for (uint32_t c = it->cluster(); valid(c) && have < v.clusters; c = after(c)) { last = c; have++; }
    if (have >= want) return true;
    if (want - have > v.available) return false;
    if (last && last + 1 < v.clusters && !(v.fat[last + 1] & MASK)) v.hint = last + 1;     // keep it together
    for (; have < want; have++) {
        uint32_t c = allocate();
        if (last) set_fat(last, c); else it->set_cluster(c);
        last = c;
    }
    return true;
}

}

int64_t fat_mount(uint64_t start, uint64_t sectors) {
    for (Cached &c : cache) c.sector = 0;
    if (v.fat) kfree(v.fat);
    if (v.dirty) kfree(v.dirty);
    v = {};
    uint8_t b[SECTOR];
    if (sectors < 64 || !block_read(start, 1, b)) return E_DISK;
    uint32_t per_cluster = b[13], reserved = get16(b + 14), fats = b[16], fat_sectors = get32(b + 36);
    uint64_t total = get32(b + 32);
    if (get16(b + 510) != 0xAA55 || get16(b + 11) != SECTOR || !per_cluster || per_cluster & (per_cluster - 1)
        || !reserved || !fats || get16(b + 17) || get16(b + 19) || get16(b + 22) || !fat_sectors
        || fat_sectors > (64u << 20) / SECTOR || total > sectors || get16(b + 40) & 0x80 || get16(b + 42)
        || memcmp(b + 71, "SCONE      ", 11)) return E_NOT_FOUND;
    uint64_t data = reserved + uint64_t{fats} * fat_sectors;
    if (data >= total) return E_NOT_FOUND;
    uint64_t clusters = (total - data) / per_cluster + 2;
    if (clusters < 65525 + 2) return E_NOT_FOUND;               // by definition that's FAT16
    if (clusters > uint64_t{fat_sectors} * 128) clusters = uint64_t{fat_sectors} * 128;
    if (clusters > 0x0FFFFFF7) clusters = 0x0FFFFFF7;           // higher ones mean other things
    v.start = start;
    v.first_fat = start + reserved;
    v.first_data = start + data;
    v.fat_sectors = fat_sectors;
    v.fats = fats;
    v.per_cluster = per_cluster;
    v.clusters = static_cast<uint32_t>(clusters);
    v.root = get32(b + 44) & MASK;
    v.info_sector = get16(b + 48) < reserved ? get16(b + 48) : 0;
    v.hint = 2;
    if (!valid(v.root)) return E_NOT_FOUND;

    v.fat = static_cast<uint32_t *>(kmalloc(size_t{fat_sectors} * SECTOR));
    v.dirty = static_cast<uint8_t *>(kmalloc(fat_sectors));
    if (!v.fat || !v.dirty) return E_NO_MEMORY;
    memset(v.dirty, 0, fat_sectors);
    for (uint32_t i = 0; i < fat_sectors;) {
        uint32_t n = fat_sectors - i < BLOCK_MAX ? fat_sectors - i : BLOCK_MAX;
        if (!block_read(v.first_fat + i, n, v.fat + i * 128)) return E_DISK;
        i += n;
    }
    for (uint32_t c = 2; c < v.clusters; c++) if (!(v.fat[c] & MASK)) v.available++;
    return 0;
}

// The same layout as tools/mkdisk.cpp, after a partition table.
int64_t fat_format(uint64_t disk_sectors) {
    constexpr uint64_t MOST = uint64_t{128} << 21;              // 128 GB, or the FAT would take up too much memory
    if (disk_sectors < 40 * 2048) return E_FULL;                // FAT32 can't be this small
    uint64_t space = disk_sectors - FAT_START;
    uint32_t total = static_cast<uint32_t>(space < MOST ? space : MOST), reserved = 32, per_cluster = 1;
    while (per_cluster < 64 && total / (per_cluster * 2) > 130000) per_cluster *= 2;
    uint32_t fat = 1;
    while ((total - reserved - 2 * fat) / per_cluster + 2 > fat * 128) fat++;
    uint32_t clusters = (total - reserved - 2 * fat) / per_cluster;

    static uint8_t block[BLOCK_MAX * SECTOR];
    memset(block, 0, sizeof block);
    uint32_t used = reserved + 2 * fat + per_cluster;           // up to the end of the root folder
    for (uint32_t i = 0; i < used;) {
        uint32_t n = used - i < BLOCK_MAX ? used - i : BLOCK_MAX;
        if (!write_sectors(FAT_START + i, n, block)) return E_DISK;
        i += n;
    }
    auto put = [&](uint64_t sector) {
        bool ok = write_sectors(sector, 1, block);
        memset(block, 0, SECTOR);
        return ok;
    };
    memcpy(block, "SCONE      \x08", 12);                       // the label, which is the root folder's first entry
    put_date(block + 22);
    if (!put(FAT_START + reserved + 2 * fat)) return E_DISK;
    for (uint32_t copy = 0; copy < 2; copy++) {
        put32(block, 0x0FFFFFF8);
        put32(block + 4, LAST);
        put32(block + 8, LAST);
        if (!put(FAT_START + reserved + copy * fat)) return E_DISK;
    }
    for (uint32_t i = 0; i < 2; i++) {
        uint32_t copy = i ? 0 : 6;                              // the spare one first
        put32(block, 0x41615252);
        put32(block + 484, 0x61417272);
        put32(block + 488, clusters - 1);
        put32(block + 492, 3);
        put16(block + 510, 0xAA55);
        if (!put(FAT_START + copy + 1)) return E_DISK;
        memcpy(block, "\xEB\x58\x90SCONE   ", 11);
        put16(block + 11, SECTOR);
        block[13] = static_cast<uint8_t>(per_cluster);
        put16(block + 14, reserved);
        block[16] = 2;                                          // copies of the FAT
        block[21] = 0xF8;                                       // a hard disk
        put16(block + 24, 63);
        put16(block + 26, 255);
        put32(block + 28, FAT_START);
        put32(block + 32, total);
        put32(block + 36, fat);
        put32(block + 44, 2);                                   // the root folder's cluster
        put16(block + 48, 1);
        put16(block + 50, 6);
        block[64] = 0x80;
        block[66] = 0x29;
        put32(block + 67, static_cast<uint32_t>(fat_clock()));
        memcpy(block + 71, "SCONE      FAT32   ", 19);
        put16(block + 510, 0xAA55);
        if (!put(FAT_START + copy)) return E_DISK;
    }
    // The table of partitions comes last. Without it, the disk isn't ours yet.
    memset(block + 447, 0xFF, 7);
    block[450] = 0x0C;                                          // FAT32
    put32(block + 454, FAT_START);
    put32(block + 458, total);
    put16(block + 510, 0xAA55);
    return put(0) && block_flush() ? 0 : int64_t{E_DISK};
}

int64_t fat_info(const char *path, FatItem *out) {
    Item it;
    uint32_t parent;
    char leaf[256];
    int64_t r = find(path, &it, &parent, leaf);
    if (!r) describe(it, out);
    return r;
}

int64_t fat_next(const char *path, int64_t *position, FatItem *out) {
    Item it;
    uint32_t parent;
    char leaf[256];
    if (int64_t r = find(path, &it, &parent, leaf)) return r;
    if (!it.folder()) return E_NOT_FOLDER;
    if (!valid(it.cluster())) return E_DISK;
    if (*position < 0 || *position >= MAX_ENTRIES) return 0;
    Walk w = {it.cluster()};
    while (w.cluster && w.index < *position) w.next();
    int64_t r = read_item(w, &it);
    *position = w.index;
    if (r > 0) describe(it, out);
    return r;
}

int64_t fat_read(const char *path, int64_t offset, void *to, size_t n) {
    Item it;
    uint32_t parent;
    char leaf[256];
    if (int64_t r = find(path, &it, &parent, leaf)) return r;
    if (it.folder()) return E_IS_FOLDER;
    if (offset < 0) return E_INVALID;
    if (offset >= it.size()) return 0;
    if (n > it.size() - static_cast<uint64_t>(offset)) n = it.size() - static_cast<uint64_t>(offset);
    return transfer(it.cluster(), static_cast<uint64_t>(offset), static_cast<uint8_t *>(to), n, false) ? static_cast<int64_t>(n) : E_DISK;
}

int64_t fat_write(const char *path, int64_t offset, const void *from, size_t n, bool replace) {
    Item it;
    uint32_t parent;
    char leaf[256];
    int64_t r = find(path, &it, &parent, leaf);
    if (r == E_NOT_FOUND && parent) {
        if (offset > 0) return E_INVALID;
        uint8_t entry[32] = {};
        entry[11] = ARCHIVE;
        put_date(entry + 14);
        memcpy(entry + 22, entry + 14, 4);
        memcpy(entry + 18, entry + 16, 2);
        if ((r = add_entry(parent, leaf, entry))) return r;
        r = find(path, &it, &parent, leaf);
    }
    if (r) return r;
    if (it.folder()) return E_IS_FOLDER;
    if (it.entry[11] & READ_ONLY) return E_DENIED;
    if (replace && (it.size() || it.cluster())) {
        uint32_t old = it.cluster();
        it.set_cluster(0);
        put32(it.entry + 28, 0);
        if (!save_entry(&it)) return E_DISK;
        free_chain(old);
        if (!save_fat()) return E_DISK;
    }
    if (offset == FAT_APPEND) offset = it.size();
    if (offset < 0 || offset > it.size()) return E_INVALID;
    uint64_t end = static_cast<uint64_t>(offset) + n;
    if (end > 0xFFFFFFFF) return E_TOO_BIG;
    if (!grow(&it, (end + cluster_bytes() - 1) / cluster_bytes())) return E_FULL;
    if (n && !transfer(it.cluster(), static_cast<uint64_t>(offset), static_cast<uint8_t *>(const_cast<void *>(from)), n, true)) return E_DISK;
    if (!save_fat()) return E_DISK;
    if (end > it.size()) put32(it.entry + 28, static_cast<uint32_t>(end));
    it.entry[11] |= ARCHIVE;
    put_date(it.entry + 22);
    memcpy(it.entry + 18, it.entry + 24, 2);
    return save_entry(&it) && block_flush() ? static_cast<int64_t>(n) : E_DISK;
}

int64_t fat_make_folder(const char *path) {
    Item it;
    uint32_t parent;
    char leaf[256];
    int64_t r = find(path, &it, &parent, leaf);
    if (!r) return E_EXISTS;
    if (r != E_NOT_FOUND || !parent) return r;
    uint16_t units[260];
    if (to_utf16(leaf, units) < 0) return E_BAD_NAME;
    uint32_t cluster = allocate();
    if (!cluster) return E_FULL;
    if (!clear_cluster(cluster)) return E_DISK;

    // Every folder has entries for itself and the one it's in. 0 means the root.
    uint8_t entry[32] = {};
    entry[11] = FOLDER;
    put_date(entry + 14);
    memcpy(entry + 22, entry + 14, 4);
    memcpy(entry + 18, entry + 16, 2);
    put16(entry + 20, cluster >> 16);
    put16(entry + 26, cluster);
    uint8_t dots[64];
    memcpy(dots, entry, 32);
    memcpy(dots + 32, entry, 32);
    memcpy(dots, ".          ", 11);
    memcpy(dots + 32, "..         ", 11);
    uint32_t up = parent == v.root ? 0 : parent;
    put16(dots + 32 + 20, up >> 16);
    put16(dots + 32 + 26, up);
    if (!write_cached(sector_of(cluster), 0, dots, sizeof dots) || !save_fat()) return E_DISK;
    r = add_entry(parent, leaf, entry);
    if (r && r != E_DISK) {
        free_chain(cluster);
        if (!save_fat()) return E_DISK;
    }
    return r ? r : block_flush() ? 0 : int64_t{E_DISK};
}

int64_t fat_delete(const char *path) {
    Item it;
    uint32_t parent;
    char leaf[256];
    if (int64_t r = find(path, &it, &parent, leaf)) return r;
    if (it.root || it.entry[11] & READ_ONLY) return E_DENIED;
    if (it.folder()) {
        if (!valid(it.cluster())) return E_DISK;
        Walk w = {it.cluster()};
        Item inside;
        int64_t r = read_item(w, &inside);
        if (r) return r < 0 ? r : int64_t{E_NOT_EMPTY};
    }
    if (remove_entry(parent, &it)) return E_DISK;
    free_chain(it.cluster());
    return save_fat() && block_flush() ? 0 : int64_t{E_DISK};
}

int64_t fat_move(const char *from, const char *to) {
    Item it, there;
    uint32_t old_parent, parent;
    char leaf[256];
    if (int64_t r = find(from, &it, &old_parent, leaf)) return r;
    if (it.root) return E_DENIED;
    int64_t r = find(to, &there, &parent, leaf, it.folder() ? it.cluster() : 0);     // not into itself
    bool same = !r && !there.root && there.sector == it.sector && there.offset == it.offset;    // e.g. just changing capitals
    if (!r && !same) return E_EXISTS;
    if (r && (r != E_NOT_FOUND || !parent)) return r;
    if (same && !strcmp(it.name, leaf)) return 0;
    uint8_t entry[32];
    memcpy(entry, it.entry, 32);
    if ((r = add_entry(parent, leaf, entry))) return r;
    if (it.folder() && parent != old_parent) {
        uint8_t up[2];
        uint32_t c = parent == v.root ? 0 : parent;
        put16(up, c >> 16);
        if (!write_cached(sector_of(it.cluster()), 32 + 20, up, 2)) return E_DISK;
        put16(up, c);
        if (!write_cached(sector_of(it.cluster()), 32 + 26, up, 2)) return E_DISK;
    }
    return !remove_entry(old_parent, &it) && block_flush() ? 0 : int64_t{E_DISK};
}

void fat_space(uint64_t *total, uint64_t *available) {
    *total = v.fat ? uint64_t{v.clusters - 2} * cluster_bytes() : 0;
    *available = uint64_t{v.available} * cluster_bytes();
}
