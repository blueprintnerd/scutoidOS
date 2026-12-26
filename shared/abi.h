#pragma once
#include <stdint.h>

// What the kernel and programs agree on: system calls and messages.
//
// Programs make a system call with `int 0x80`: number in rax, arguments in rdi,
// rsi, rdx, r10, result in rax. Negative results are errors.

enum Syscall : uint64_t {
    SYS_EXIT,           // (status)
    SYS_SEND,           // (pid, Message *)             wait until it's received
    SYS_RECV,           // (from, Message *, timeout_ms) from: a pid or ANYONE
    SYS_CALL,           // (pid, Message *)             send, then wait for the reply
    SYS_REPLY,          // (pid, Message *)             never waits; fails if they aren't listening
    SYS_NOTIFY,         // (pid, bits)                  never waits
    SYS_PENDING,        // (mask) -> which of those notifications had arrived; clears them
    SYS_SPAWN,          // (name, args, args_length) -> pid, not running yet
    SYS_START,          // (pid)                        children only
    SYS_KILL,           // (pid)                        children only, except for init
    SYS_WAIT,           // (Exit *) -> pid of a child that has ended, or 0
    SYS_GRANT,          // (pid, Grant, a, b)           init only
    SYS_MAP_PHYS,       // (address, length) -> pointer needs GRANT_MEMORY
    SYS_SHM_CREATE,     // (length, void **) -> id
    SYS_SHM_SHARE,      // (id, pid)                    let one other process map it
    SYS_SHM_MAP,        // (id) -> pointer
    SYS_SHM_UNMAP,      // (pointer)
    SYS_INFO,           // (SystemInfo *)
    SYS_TASKS,          // (TaskInfo *, max) -> how many
};

enum : int64_t { ANYONE = -1, FOREVER = -1 };
enum : int { KERNEL_PID = 0, INIT_PID = 1 };

enum Error : int64_t {
    E_DEAD = -1,        // no such process, or it ended while we waited
    E_TIMEOUT = -2,
    E_DENIED = -3,
    E_INVALID = -4,
    E_NO_MEMORY = -5,
    E_BUSY = -6,        // reply: they weren't waiting for us
};

// Notifications are bits, so they can't pile up and sending one can't block.
// They reach SYS_RECV(ANYONE) as a message from KERNEL_PID with the bits in a[0].
enum Notification : uint32_t {
    N_CHILD = 1 << 0,           // a child ended: call SYS_WAIT
    N_INTERRUPT = 1 << 1,       // Ctrl+C
    N_KILL = 1 << 2,            // Ctrl+backslash: the shell kills what it's running
    N_IRQ = 1 << 16,            // N_IRQ << n for interrupt line n
};

enum Grant : uint64_t {
    GRANT_PORTS,        // (first, last) I/O ports
    GRANT_IRQ,          // (line) be notified of a hardware interrupt
    GRANT_MEMORY,       // (address, length) physical memory
};

struct Message {
    int32_t from;       // filled in by the kernel, so it can be trusted
    int32_t type;
    int64_t a[5];
    int32_t size;       // bytes of data used
    char data[460];
};
static_assert(sizeof(Message) == 512);

struct Exit {
    int32_t pid;
    int32_t status;     // what it passed to exit, if it wasn't killed
    int32_t fault;      // CPU exception number, KILLED, or -1 if it ended normally
    uint64_t rip, address;
    static constexpr int32_t KILLED = 100, OUT_OF_MEMORY = 101;
};

struct SystemInfo {
    uint64_t uptime_ms;
    int64_t boot_time;          // seconds since 1970 when we booted, or 0 if unknown
    uint64_t memory_total, memory_free;
    int32_t pid;                // of the caller
    // The screen. address is physical, and 0 if there isn't one we can use.
    uint64_t fb_address;
    uint32_t fb_width, fb_height, fb_pitch;
    uint8_t fb_red_shift, fb_green_shift, fb_blue_shift;
};

struct TaskInfo {
    int32_t pid, parent;
    char name[16];
    char state;                 // 'r'unning, 'w'aiting, 's'uspended, 'z'ombie
    uint64_t memory;            // bytes
    uint64_t cpu_ms;
};

// Where things go in every program's address space.
constexpr uint64_t USER_ARGS = 0x0000700000000000, ARGS_MAX = 4096;
constexpr uint64_t USER_HEAP = 0x0000100000000000, USER_HEAP_MAX = 1ull << 30;     // appears as it's touched
constexpr uint64_t USER_SHARED = 0x0000200000000000;
constexpr uint64_t USER_STACK_TOP = 0x00007ffffffff000, USER_STACK_MAX = 8ull << 20;  // so does this
constexpr uint64_t USER_END = 0x0000800000000000;

// ---- messages between the servers -------------------------------------------------

enum MessageType : int32_t {
    MSG_NOTIFY,

    // to init
    MSG_LOOKUP,         // data: service name -> a[0]: pid, or 0
    MSG_RESTART,        // data: service name -> a[0]: 1 if there is one
    MSG_REBOOT,
    MSG_SHUTDOWN,

    // to console, from programs
    MSG_WRITE,          // data: text
    MSG_READ_EVENT,     // a[0]: timeout in ms -> a[0]: EventType, a[1..]: see Event
    MSG_CLEAR_EVENTS,
    MSG_FOREGROUND,     // a[0]: pid that Ctrl+C goes to, or 0
    MSG_GFX_BEGIN,      // -> a[0]: shared memory id, or an Error; a[1], a[2]: size
    MSG_GFX_FLUSH,      // -> a[0]: 0 or an Error
    MSG_GFX_CURSOR,     // a[0]: show the mouse pointer?
    MSG_GFX_END,
    MSG_MOUSE_WHERE,    // -> a[0], a[1]: position; a[2], a[3]: screen size

    // to console, from drivers
    MSG_KEY,            // a[0]: key
    MSG_MOUSE,          // a[0], a[1]: movement; a[2]: buttons
    MSG_SERIAL_READY,   // the serial driver wants text. Answered, when there is some, with:
    MSG_SERIAL_TEXT,    // data: text
};
