// Makes an empty FAT32 disk for scone: mkdisk FILE [MEGABYTES]
// Runs on your computer, not in scone. `make` uses it when there's no disk.img.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

static void put(std::vector<uint8_t> &b, size_t at, uint32_t value, int bytes) {
    while (bytes--) { b[at++] = static_cast<uint8_t>(value); value >>= 8; }
}

int main(int argc, char **argv) {
    long megabytes = argc > 2 ? atol(argv[2]) : 128;
    if (argc < 2 || megabytes < 34 || megabytes > 65536) {
        fprintf(stderr, "usage: mkdisk FILE [MEGABYTES], from 34 to 65536\n");
        return 1;
    }
    uint32_t total = static_cast<uint32_t>(megabytes * 2048), reserved = 32, per_cluster = 1;
    // FAT32 needs at least 65525 clusters. Bigger ones mean less to keep track of.
    while (per_cluster < 64 && total / (per_cluster * 2) > 130000) per_cluster *= 2;
    uint32_t fat = 1;
    while ((total - reserved - 2 * fat) / per_cluster + 2 > fat * 128) fat++;
    uint32_t clusters = (total - reserved - 2 * fat) / per_cluster;

    std::vector<uint8_t> boot(512), info(512), table(512), root(512);
    memcpy(&boot[0], "\xEB\x58\x90SCONE   ", 11);
    put(boot, 11, 512, 2);
    put(boot, 13, per_cluster, 1);
    put(boot, 14, reserved, 2);
    put(boot, 16, 2, 1);                    // copies of the FAT
    put(boot, 21, 0xF8, 1);                 // a hard disk
    put(boot, 24, 63, 2);
    put(boot, 26, 255, 2);
    put(boot, 32, total, 4);
    put(boot, 36, fat, 4);
    put(boot, 44, 2, 4);                    // the root folder's cluster
    put(boot, 48, 1, 2);                    // where `info` is
    put(boot, 50, 6, 2);                    // and a spare copy of both
    put(boot, 64, 0x80, 1);
    put(boot, 66, 0x29, 1);
    put(boot, 67, static_cast<uint32_t>(time(nullptr)), 4);
    memcpy(&boot[71], "SCONE      FAT32   ", 19);
    put(boot, 510, 0xAA55, 2);
    put(info, 0, 0x41615252, 4);
    put(info, 484, 0x61417272, 4);
    put(info, 488, clusters - 1, 4);
    put(info, 492, 3, 4);
    put(info, 510, 0xAA55, 2);
    put(table, 0, 0x0FFFFFF8, 4);
    put(table, 4, 0x0FFFFFFF, 4);
    put(table, 8, 0x0FFFFFFF, 4);
    memcpy(&root[0], "SCONE      \x08", 12);
    put(root, 24, 1 << 5 | 1, 2);

    FILE *f = fopen(argv[1], "wb");
    if (!f) { perror(argv[1]); return 1; }
    auto write = [&](uint64_t sector, const std::vector<uint8_t> &data) {
        return !fseek(f, static_cast<long>(sector * 512), SEEK_SET) && fwrite(data.data(), 512, 1, f) == 1;
    };
    // The rest of the file is left as zeros, which is what an empty disk needs.
    bool ok = write(0, boot) && write(1, info) && write(6, boot) && write(7, info) && write(reserved, table)
        && write(reserved + fat, table) && write(reserved + 2 * fat, root) && write(total - 1, std::vector<uint8_t>(512));
    if (fclose(f) || !ok) { perror(argv[1]); return 1; }
}
