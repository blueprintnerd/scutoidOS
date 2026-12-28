#include "fat32.h"
#include "scone.h"
#include "sys.h"

// The file server. Programs send it paths, and their data goes through memory
// they share with it (user/lib/files.cpp is their side). It remembers nothing
// about them between messages: there are no open files.

namespace {

int64_t disk_pid;
uint8_t *buffer;                // shared with the disk driver
int disk_number;
bool mounted;

// Asks the disk driver, starting over with a new one if it has crashed.
int64_t disk_call(int type, int64_t sector, int64_t count, const void *write_from = nullptr) {
    for (int attempt = 0; attempt < 200; attempt++) {
        Message m;
        m.size = 0;
        if (!disk_pid) {
            if (!(disk_pid = lookup_service("disk"))) {
                if (!attempt) return E_NO_DISK;         // there isn't one
                sys_recv(INIT_PID, &m, 10);             // init is restarting it
                continue;
            }
            m.type = MSG_DISK_OPEN;
            int64_t r = sys_call(disk_pid, &m);
            int64_t address = !r && m.a[0] > 0 ? syscall(SYS_SHM_MAP, static_cast<uint64_t>(m.a[0])) : int64_t{E_DEAD};
            if (address < 0) { disk_pid = 0; sys_recv(INIT_PID, &m, 10); continue; }
            buffer = reinterpret_cast<uint8_t *>(address);
        }
        if (write_from) memcpy(buffer, write_from, static_cast<size_t>(count) * SECTOR);
        m.type = type;
        m.a[0] = disk_number;
        m.a[1] = sector;
        m.a[2] = count;
        m.size = 0;
        if (sys_call(disk_pid, &m) == 0) return m.a[0];
        syscall(SYS_SHM_UNMAP, as_arg(buffer));
        disk_pid = 0;
    }
    return E_DISK;
}

// Uses the first disk that's ours, or that has a partition that is.
int64_t mount() {
    int64_t sectors, best = E_NO_DISK;
    for (disk_number = 0; (sectors = disk_call(MSG_DISK_SIZE, 0, 0)) > 0; disk_number++) {
        if (fat_mount(0, static_cast<uint64_t>(sectors)) == 0) return 0;
        uint8_t table[SECTOR];
        if (!block_read(0, 1, table)) { best = E_DISK; continue; }
        if (table[510] != 0x55 || table[511] != 0xAA) continue;
        for (int i = 0; i < 4; i++) {
            const uint8_t *p = table + 446 + i * 16;
            uint32_t start, length;
            memcpy(&start, p + 8, 4);
            memcpy(&length, p + 12, 4);
            if ((p[4] != 0x0B && p[4] != 0x0C) || start >= sectors || length > sectors - start) continue;
            if (fat_mount(start, length) == 0) return 0;
        }
    }
    return best;
}

// Is there really nothing on this disk? Looks at both ends, and at places in between.
bool is_empty(int64_t sectors) {
    static uint8_t block[BLOCK_MAX * SECTOR];
    constexpr int64_t ENDS = 2048, PLACES = 16;                 // 1 MB at each end
    auto zeros = [&](int64_t at) {
        auto n = static_cast<uint32_t>(sectors - at < BLOCK_MAX ? sectors - at : BLOCK_MAX);
        if (!block_read(static_cast<uint64_t>(at), n, block)) return false;
        for (uint32_t i = 0; i < n * SECTOR; i++) if (block[i]) return false;
        return true;
    };
    for (int64_t i = 0; i < ENDS && i < sectors; i += BLOCK_MAX) if (!zeros(i)) return false;
    for (int64_t i = sectors > ENDS ? sectors - ENDS : 0; i < sectors; i += BLOCK_MAX) if (!zeros(i)) return false;
    for (int64_t i = 1; i < PLACES; i++) if (!zeros(sectors / PLACES * i)) return false;
    return true;
}

// These work without a disk for files. `disk_number` is the one with the files, so put it back.
int64_t about_disk(Message &m) {
    if (m.a[0] < 0 || m.a[0] > 1000) return E_NO_DISK;
    int files_on = disk_number;
    disk_number = static_cast<int>(m.a[0]);
    int64_t r = disk_call(MSG_DISK_SIZE, 0, 0), sectors = r;
    if (r > 0) {
        bool ours = mounted && disk_number == files_on, empty = !ours && is_empty(sectors);
        r = 0;
        if (m.type == MSG_DISK_INFO) {
            m.a[1] = sectors * SECTOR;
            m.a[2] = ours ? DISK_SCONE : empty ? DISK_EMPTY : DISK_OTHER;
        } else r = mounted ? E_EXISTS : !empty ? E_DENIED : fat_format(static_cast<uint64_t>(sectors));
    } else if (!r) r = E_NO_DISK;
    disk_number = files_on;
    return r;
}

// Whether a message has `count` strings in it.
bool has_paths(Message &m, int count) {
    for (int i = 0; i < m.size; i++) if (!m.data[i] && !--count) return true;
    return false;
}

void put_item(Message &m, const FatItem &f) {
    m.a[1] = static_cast<int64_t>(f.size);
    m.a[2] = f.folder;
    m.a[3] = f.modified;
    m.size = static_cast<int32_t>(strlen(f.name)) + 1;
    memcpy(m.data, f.name, static_cast<size_t>(m.size));
}

int64_t handle(Message &m) {
    bool about = m.type == MSG_DISK_INFO || m.type == MSG_DISK_FORMAT;
    if (!about && !has_paths(m, m.type == MSG_FILE_MOVE ? 2 : m.type == MSG_FILE_SPACE ? 0 : 1) && m.type != MSG_FILE_SPACE) return E_INVALID;
    if (!mounted) {
        int64_t r = mount();
        mounted = !r;
        if (r && !about) return r;
    }
    if (about) return about_disk(m);
    switch (m.type) {
    case MSG_FILE_INFO: {
        FatItem f;
        int64_t r = fat_info(m.data, &f);
        if (!r) put_item(m, f);
        return r;
    }
    case MSG_FILE_NEXT: {
        FatItem f;
        int64_t position = m.a[0], r = fat_next(m.data, &position, &f);
        if (r > 0) put_item(m, f);
        m.a[4] = position;
        return r;
    }
    case MSG_FILE_READ:
    case MSG_FILE_WRITE: {
        uint64_t length = 0;
        int64_t address = syscall(SYS_SHM_MAP, static_cast<uint64_t>(m.a[0]), as_arg(&length));
        if (address < 0) return E_INVALID;
        auto *data = reinterpret_cast<uint8_t *>(address);
        int64_t r = E_INVALID;
        if (m.a[2] >= 0 && static_cast<uint64_t>(m.a[2]) <= length) {
            auto n = static_cast<size_t>(m.a[2]);
            r = m.type == MSG_FILE_READ ? fat_read(m.data, m.a[1], data, n) : fat_write(m.data, m.a[1], data, n, m.a[3]);
        }
        syscall(SYS_SHM_UNMAP, static_cast<uint64_t>(address));
        return r;
    }
    case MSG_FILE_DELETE: return fat_delete(m.data);
    case MSG_FILE_MOVE: return fat_move(m.data, m.data + strlen(m.data) + 1);
    case MSG_FOLDER_MAKE: return fat_make_folder(m.data);
    case MSG_FILE_SPACE: {
        uint64_t total, available;
        fat_space(&total, &available);
        m.a[1] = static_cast<int64_t>(total);
        m.a[2] = static_cast<int64_t>(available);
        return 0;
    }
    default: return E_INVALID;
    }
}

}

bool block_read(uint64_t sector, uint32_t count, void *to) {
    if (disk_call(MSG_DISK_READ, static_cast<int64_t>(sector), count)) return false;
    memcpy(to, buffer, size_t{count} * SECTOR);
    return true;
}
bool block_write(uint64_t sector, uint32_t count, const void *from) {
    return !disk_call(MSG_DISK_WRITE, static_cast<int64_t>(sector), count, from);
}
bool block_flush() { return !disk_call(MSG_DISK_FLUSH, 0, 0); }
int64_t fat_clock() { return unix_time(); }

int main(int, char **) {
    for (;;) {
        Message m;
        if (sys_recv(ANYONE, &m) || m.type == MSG_NOTIFY) continue;
        int from = m.from;
        int64_t r = handle(m);
        // What we remember of the FAT may not match the disk now, so read it again.
        if (r == E_DISK) mounted = false;
        if (r < 0) m.size = 0;
        m.a[0] = r;
        sys_reply(from, &m);
    }
}
