#include "shell.h"

// Commands for the disk. There's no current folder: `notes.txt` means `/notes.txt`.

static bool failed(const char *what, int64_t result) {
    if (result < 0) kprintf("\x1b[91m%s: %s\x1b[0m\n", what, error_text(result));
    return result < 0;
}

// If `to` is a folder, things go inside it and keep their name.
static void into_folder(const char *from, const char *to, char *out, size_t size) {
    FileInfo f, g;
    const char *slash = "";
    if (file_info(to, &f) == 0 && f.folder && file_info(from, &g) == 0) {
        size_t n = strlen(to);
        if (n && to[n - 1] != '/') slash = "/";
        ksnprintf(out, size, "%s%s%s", to, slash, g.name);
    } else ksnprintf(out, size, "%s", to);
}

COMMAND(ls, "list files: ls [FOLDER]") {
    const char *folder = argc > 1 ? argv[1] : "/";
    FileInfo f = {};
    while (next_file(folder, &f) && !check_interrupt()) {
        if (f.folder) kprintf("  %10s  \x1b[96m%s/\x1b[0m\n", "", f.name);
        else kprintf("  %10lu  %s\n", f.size, f.name);
    }
    if (failed(folder, f.error)) return;
    uint64_t total, available;
    if (!disk_space(&total, &available)) kprintf("\x1b[90m  %lu KB free of %lu KB\x1b[0m\n", available / 1024, total / 1024);
}

COMMAND(cat, "show what's in a file: cat FILE") {
    if (argc < 2) { print("usage: cat FILE\n"); return; }
    static char data[4096];
    int64_t n, at = 0;
    char last = '\n';
    while ((n = read_file(argv[1], data, sizeof data, at)) > 0 && !check_interrupt()) {
        console_write(data, static_cast<size_t>(n));
        last = data[n - 1];
        at += n;
    }
    if (last != '\n') print("\n");
    failed(argv[1], n);
}

COMMAND(write, "add a line to a file: write FILE TEXT...") {
    if (argc < 3) { print("usage: write FILE TEXT...\n"); return; }
    char line[600];
    size_t n = 0;
    for (int i = 2; i < argc; i++) n += static_cast<size_t>(ksnprintf(line + n, sizeof line - n, "%s%s", argv[i], i + 1 < argc ? " " : "\n"));
    failed(argv[1], write_file(argv[1], line, n, FILE_END));
}

COMMAND(mkdir, "make a folder: mkdir FOLDER") {
    if (argc < 2) { print("usage: mkdir FOLDER\n"); return; }
    failed(argv[1], make_folder(argv[1]));
}

COMMAND(rm, "delete files or empty folders: rm FILE...") {
    if (argc < 2) { print("usage: rm FILE...\n"); return; }
    for (int i = 1; i < argc; i++) failed(argv[i], delete_file(argv[i]));
}

COMMAND(mv, "move or rename: mv FROM TO") {
    if (argc != 3) { print("usage: mv FROM TO\n"); return; }
    char to[600];
    into_folder(argv[1], argv[2], to, sizeof to);
    failed(argv[1], move_file(argv[1], to));
}

COMMAND(cp, "copy a file: cp FROM TO") {
    if (argc != 3) { print("usage: cp FROM TO\n"); return; }
    char to[600];
    into_folder(argv[1], argv[2], to, sizeof to);
    FileInfo f, g;
    if (failed(argv[1], file_info(argv[1], &f))) return;
    if (f.folder) { kprintf("%s is a folder\n", argv[1]); return; }
    // Saving empties the file first, so copying onto anything that's there could lose it.
    if (file_info(to, &g) == 0) { kprintf("%s already exists\n", to); return; }
    constexpr size_t PIECE = 256 * 1024;
    auto *data = static_cast<char *>(kmalloc(PIECE));
    if (!data) { print("out of memory\n"); return; }
    if (failed(to, save_file(to, "", 0))) return;
    int64_t n, at = 0;
    while ((n = read_file(argv[1], data, PIECE, at)) > 0) {
        if (check_interrupt() || failed(to, write_file(to, data, static_cast<size_t>(n), at))) { delete_file(to); return; }
        at += n;
    }
    failed(argv[1], n);
}

COMMAND(format, "set up an empty disk to keep files on: format [DISK]") {
    static const char *const uses[] = {"empty", "your files are on this one", "has something else on it"};
    DiskInfo d;
    int count = 0, empty = 0, chosen = 0;
    bool ready = false;
    for (; disk_info(count, &d); count++) {
        kprintf("  disk %d  %8lu MB  %s\n", count + 1, d.size >> 20, uses[d.use]);
        if (d.use == DISK_EMPTY) { empty++; chosen = count + 1; }
        if (d.use == DISK_SCONE) ready = true;
    }
    if (!count) { print("There's no disk. Attach a SATA or IDE one, then start scone again.\n"); return; }
    if (ready) { print("There's nothing to do.\n"); return; }
    if (argc > 1) chosen = strlen(argv[1]) == 1 ? argv[1][0] - '0' : 0;
    else if (!empty) { print("None of them are empty, and scone won't erase a disk that isn't.\n"); return; }
    else if (empty > 1) { print("Which one? Type 'format' and its number.\n"); return; }
    if (chosen < 1 || !disk_info(chosen - 1, &d)) { print("There's no disk with that number.\n"); return; }
    if (d.use != DISK_EMPTY) { kprintf("Disk %d isn't empty, and scone won't erase it.\n", chosen); return; }
    if (d.size < 40 << 20) { print("It's too small. It has to be at least 40 MB.\n"); return; }
    char question[80], answer[8];
    ksnprintf(question, sizeof question, "Keep files on disk %d? (y/n) ", chosen);
    if (readline(question, answer, sizeof answer) < 1 || (answer[0] != 'y' && answer[0] != 'Y')) return;
    int64_t r = format_disk(chosen - 1);
    if (!failed("format", r)) print("Done. Files you save now stay there.\n");
}
