#include "scone.h"
#include "sys.h"

// Files: messages to the fat32 server. Names go in the message, and what's in
// the files goes through memory shared with it for as long as the message takes.

namespace {

int64_t server;
constexpr size_t PIECE = 64 * 1024;

// Tries again if the server crashed, unless that might do the same thing twice.
int64_t ask(Message *m, int64_t shared = 0, bool again = true) {
    Message copy = *m;
    for (int attempt = 0; attempt < 200; attempt++) {
        if (!server && !(server = lookup_service("fat32"))) { sys_recv(INIT_PID, m, 10); continue; }
        if (shared) syscall(SYS_SHM_SHARE, static_cast<uint64_t>(shared), static_cast<uint64_t>(server));
        *m = copy;
        int64_t r = sys_call(server, m);
        if (!r) return m->a[0];
        server = 0;
        if (r != E_DEAD) return r;
        if (!again) return E_DISK;
    }
    return E_NO_DISK;
}

bool put_path(Message *m, const char *path) {
    size_t n = strlen(path) + 1;
    if (n > sizeof m->data - static_cast<size_t>(m->size)) return false;
    memcpy(m->data + m->size, path, n);
    m->size += static_cast<int32_t>(n);
    return true;
}

int64_t simple(int type, const char *path, const char *path2 = nullptr) {
    Message m = {};
    m.type = type;
    if (!put_path(&m, path) || (path2 && !put_path(&m, path2))) return E_BAD_NAME;
    return ask(&m, 0, false);
}

void get_info(const Message &m, FileInfo *f) {
    ksnprintf(f->name, sizeof f->name, "%s", m.data);
    f->size = static_cast<uint64_t>(m.a[1]);
    f->folder = m.a[2];
    f->modified = m.a[3];
}

// Moves up to PIECE bytes.
int64_t transfer(int type, const char *path, int64_t offset, void *data, size_t n, bool replace) {
    Message m = {};
    m.type = type;
    if (!put_path(&m, path)) return E_BAD_NAME;
    void *shared;
    int64_t id = syscall(SYS_SHM_CREATE, n ? n : 1, as_arg(&shared));
    if (id < 0) return id;
    bool writing = type == MSG_FILE_WRITE;
    if (writing) memcpy(shared, data, n);
    m.a[0] = id;
    m.a[1] = offset;
    m.a[2] = static_cast<int64_t>(n);
    m.a[3] = replace;
    int64_t r = ask(&m, id, offset != FILE_END);
    if (!writing && r > 0) memcpy(data, shared, static_cast<size_t>(r));
    syscall(SYS_SHM_UNMAP, as_arg(shared));
    return r;
}

int64_t write_all(const char *path, int64_t offset, const void *data, size_t n, bool replace) {
    auto *p = static_cast<char *>(const_cast<void *>(data));
    size_t done = 0;
    do {
        size_t piece = n - done < PIECE ? n - done : PIECE;
        int64_t r = transfer(MSG_FILE_WRITE, path, offset, p + done, piece, replace && !done);
        if (r < 0) return r;
        done += piece;
        if (offset != FILE_END) offset += static_cast<int64_t>(piece);
    } while (done < n);
    return static_cast<int64_t>(n);
}

}

int64_t read_file(const char *path, void *data, size_t size, int64_t offset) {
    size_t done = 0;
    while (done < size) {
        size_t piece = size - done < PIECE ? size - done : PIECE;
        int64_t r = transfer(MSG_FILE_READ, path, offset + static_cast<int64_t>(done), static_cast<char *>(data) + done, piece, false);
        if (r < 0) return r;
        done += static_cast<size_t>(r);
        if (static_cast<size_t>(r) < piece) break;
    }
    return static_cast<int64_t>(done);
}

int64_t write_file(const char *path, const void *data, size_t size, int64_t offset) { return write_all(path, offset, data, size, false); }
int64_t save_file(const char *path, const void *data, size_t size) { return write_all(path, 0, data, size, true); }

char *load_file(const char *path, size_t *size, int64_t *error) {
    FileInfo f;
    int64_t r = file_info(path, &f);
    char *data = nullptr;
    if (!r && f.folder) r = E_IS_FOLDER;
    if (!r && !(data = static_cast<char *>(kmalloc(f.size + 1)))) r = E_NO_MEMORY;
    if (!r) r = read_file(path, data, f.size);
    if (error) *error = r < 0 ? r : 0;
    if (r < 0) { kfree(data); return nullptr; }
    data[r] = '\0';
    if (size) *size = static_cast<size_t>(r);
    return data;
}

int64_t file_info(const char *path, FileInfo *f) {
    Message m = {};
    m.type = MSG_FILE_INFO;
    if (!put_path(&m, path)) return E_BAD_NAME;
    int64_t r = ask(&m);
    if (!r) get_info(m, f);
    return r;
}

bool next_file(const char *folder, FileInfo *f) {
    Message m = {};
    m.type = MSG_FILE_NEXT;
    m.a[0] = f->position;
    f->error = put_path(&m, folder) ? ask(&m) : int64_t{E_BAD_NAME};
    if (f->error <= 0) return false;
    f->error = 0;
    get_info(m, f);
    f->position = m.a[4];
    return true;
}

int64_t delete_file(const char *path) { return simple(MSG_FILE_DELETE, path); }
int64_t move_file(const char *from, const char *to) { return simple(MSG_FILE_MOVE, from, to); }
int64_t make_folder(const char *path) { return simple(MSG_FOLDER_MAKE, path); }

int64_t disk_space(uint64_t *total, uint64_t *available) {
    Message m = {};
    m.type = MSG_FILE_SPACE;
    int64_t r = ask(&m);
    *total = r ? 0 : static_cast<uint64_t>(m.a[1]);
    *available = r ? 0 : static_cast<uint64_t>(m.a[2]);
    return r;
}

bool disk_info(int number, DiskInfo *d) {
    Message m = {};
    m.type = MSG_DISK_INFO;
    m.a[0] = number;
    if (ask(&m)) return false;
    d->size = static_cast<uint64_t>(m.a[1]);
    d->use = static_cast<DiskUse>(m.a[2]);
    return true;
}

int64_t format_disk(int number) {
    Message m = {};
    m.type = MSG_DISK_FORMAT;
    m.a[0] = number;
    return ask(&m, 0, false);
}

const char *error_text(int64_t error) {
    switch (error) {
    case E_DENIED: return "not allowed";
    case E_INVALID: return "that doesn't make sense";
    case E_NO_MEMORY: return "out of memory";
    case E_NOT_FOUND: return "not found";
    case E_EXISTS: return "already exists";
    case E_IS_FOLDER: return "it's a folder";
    case E_NOT_FOLDER: return "it's not a folder";
    case E_NOT_EMPTY: return "the folder isn't empty";
    case E_BAD_NAME: return "files can't have that name";
    case E_FULL: return "the disk is full";
    case E_TOO_BIG: return "files can't be bigger than 4 GB";
    case E_NO_DISK: return "there's no disk for files (type 'format' to set one up)";
    case E_DISK: return "the disk has a problem";
    default: return error < 0 ? "something went wrong" : "no error";
    }
}
