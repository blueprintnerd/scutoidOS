#include "scone.h"
#include "sys.h"

// Small requests (<= 512 bytes) come from per-size free lists, which makes them
// O(1). Everything else is first-fit over a list of free blocks that merge with
// their neighbours when freed.

namespace {

struct Block {
    size_t size;        // payload bytes, always a multiple of 16; low bits are flags
    Block *prev;        // the block physically before this one
};
struct FreeNode { FreeNode *next, *prev; };

constexpr size_t FREE = 1, SMALL = 2, FLAGS = 15;
constexpr size_t SMALL_MAX = 512, CHUNK = 64 * 1024;

FreeNode free_list = {&free_list, &free_list};
FreeNode *small_lists[SMALL_MAX / 16 + 1];
size_t total, used;

size_t size_of(Block *b) { return b->size & ~FLAGS; }
char *payload(Block *b) { return reinterpret_cast<char *>(b + 1); }
Block *block_of(void *p) { return static_cast<Block *>(p) - 1; }
Block *next_of(Block *b) { return reinterpret_cast<Block *>(payload(b) + size_of(b)); }

void link(Block *b) {
    auto *n = reinterpret_cast<FreeNode *>(payload(b));
    n->next = free_list.next;
    n->prev = &free_list;
    n->next->prev = n;
    free_list.next = n;
    b->size |= FREE;
}

void unlink(Block *b) {
    auto *n = reinterpret_cast<FreeNode *>(payload(b));
    n->prev->next = n->next;
    n->next->prev = n->prev;
    b->size &= ~FREE;
}

void *large_alloc(size_t size) {
    for (FreeNode *n = free_list.next; n != &free_list; n = n->next) {
        Block *b = block_of(n);
        size_t have = size_of(b);
        if (have < size) continue;
        unlink(b);
        if (have >= size + sizeof(Block) + 1024) {
            Block *after = next_of(b);
            b->size = size;
            Block *rest = next_of(b);
            rest->size = have - size - sizeof(Block);
            rest->prev = b;
            after->prev = rest;
            link(rest);
        }
        return payload(b);
    }
    return nullptr;
}

}

static void heap_init(void *base, size_t size) {
    auto start = (reinterpret_cast<uintptr_t>(base) + 15) & ~uintptr_t{15};
    size = (size - (start - reinterpret_cast<uintptr_t>(base))) & ~size_t{15};
    auto *first = reinterpret_cast<Block *>(start);
    first->size = size - 2 * sizeof(Block);
    first->prev = nullptr;
    Block *end = next_of(first);    // a permanently "used" block so merging stops here
    end->size = 0;
    end->prev = first;
    link(first);
    total = size;
}

void *kmalloc(size_t size) {
    if (size > total) return nullptr;
    size = size ? (size + 15) & ~size_t{15} : 16;
    void *p;
    if (size <= SMALL_MAX) {
        FreeNode *&list = small_lists[size / 16];
        if (!list) {
            auto *chunk = static_cast<char *>(large_alloc(CHUNK));
            if (!chunk) return nullptr;
            size_t step = size + sizeof(Block);
            for (size_t at = 0; at + step <= CHUNK; at += step) {
                auto *b = reinterpret_cast<Block *>(chunk + at);
                b->size = size | SMALL;
                auto *n = reinterpret_cast<FreeNode *>(payload(b));
                n->next = list;
                list = n;
            }
        }
        p = list;
        list = list->next;
    } else {
        p = large_alloc(size);
        if (!p) return nullptr;
    }
    used += size_of(block_of(p));
    return p;
}

void kfree(void *p) {
    if (!p) return;
    Block *b = block_of(p);
    used -= size_of(b);
    if (b->size & SMALL) {
        auto *n = static_cast<FreeNode *>(p);
        n->next = small_lists[size_of(b) / 16];
        small_lists[size_of(b) / 16] = n;
        return;
    }
    Block *next = next_of(b);
    if (next->size & FREE) {
        unlink(next);
        b->size += sizeof(Block) + size_of(next);
        next_of(b)->prev = b;
    }
    if (b->prev && (b->prev->size & FREE)) {
        Block *prev = b->prev;
        unlink(prev);
        prev->size += sizeof(Block) + size_of(b);
        next_of(prev)->prev = prev;
        b = prev;
    }
    link(b);
}

void *krealloc(void *p, size_t size) {
    size_t have = p ? size_of(block_of(p)) : 0;
    if (p && size <= have && size >= have / 2) return p;
    void *to = kmalloc(size);
    if (!to) return nullptr;
    memcpy(to, p, have < size ? have : size);
    kfree(p);
    return to;
}

size_t heap_total() { return total; }
size_t heap_used() { return used; }

void heap_start() {
    // Pages only become real memory when they're first touched, so claiming a big
    // heap costs nothing. Staying below what's free means kmalloc can fail politely.
    uint64_t size = sys_info().memory_free / 4 * 3;
    heap_init(reinterpret_cast<void *>(USER_HEAP), size < USER_HEAP_MAX ? size : USER_HEAP_MAX);
}
