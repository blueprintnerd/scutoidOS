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
    SYS_KILL,           // (pid)                        children only, without GRANT_KILL
    SYS_WAIT,           // (Exit *) -> pid of a child that has ended, or 0
    SYS_GRANT,          // (pid, Grant, a, b)           init only
    SYS_MAP_PHYS,       // (address, length, MapKind) -> pointer    needs GRANT_MEMORY
    SYS_SHM_CREATE,     // (length, void **) -> id
    SYS_SHM_SHARE,      // (id, pid)                    let one other process map it
    SYS_SHM_MAP,        // (id, uint64_t *length) -> pointer    length can be null
    SYS_SHM_UNMAP,      // (pointer)
    SYS_INFO,           // (SystemInfo *)
    SYS_TASKS,          // (TaskInfo *, max) -> how many
    SYS_PHYSICAL,       // (pointer) -> where shared memory really is     needs GRANT_DMA
    SYS_WATCH,          // (pid)                        get N_ENDED when it ends; E_DEAD if it has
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

    // from the fat32 server. error_text() has these in words.
    E_NOT_FOUND = -7,
    E_EXISTS = -8,
    E_IS_FOLDER = -9,
    E_NOT_FOLDER = -10,
    E_NOT_EMPTY = -11,
    E_BAD_NAME = -12,
    E_FULL = -13,
    E_TOO_BIG = -14,
    E_NO_DISK = -15,
    E_DISK = -16,       // the disk failed, or what's on it makes no sense
};

// Notifications are bits, so they can't pile up and sending one can't block.
// They reach SYS_RECV(ANYONE) as a message from KERNEL_PID with the bits in a[0].
enum Notification : uint32_t {
    N_CHILD = 1 << 0,           // a child ended: call SYS_WAIT
    N_INTERRUPT = 1 << 1,       // Ctrl+C
    N_ENDED = 1 << 2,           // something we watch ended: SYS_WATCH says E_DEAD for it now
    N_IRQ = 1 << 16,            // N_IRQ << n for interrupt line n
};

enum Grant : uint64_t {
    GRANT_PORTS,        // (first, last) I/O ports
    GRANT_IRQ,          // (line) be notified of a hardware interrupt
    GRANT_MEMORY,       // (address, length) physical memory
    // Learn physical addresses, to give to hardware that uses memory by itself.
    // Such hardware can reach all of memory, so its driver has to be trusted.
    GRANT_DMA,
    GRANT_KILL,         // end any process but init
};

enum MapKind : uint64_t {
    MAP_PICTURE,        // writes may be combined and reordered: fast, for the framebuffer
    MAP_REGISTERS,      // every read and write happens, in order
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
    uint64_t memory_total, memory_free;     // for programs to use
    uint64_t memory_installed;  // in the whole machine, with what the firmware and the boot files take
    int32_t pid;                // of the caller
    // The screen. address is physical, and 0 if there isn't one we can use.
    uint64_t fb_address;
    uint32_t fb_width, fb_height, fb_pitch;
    uint8_t fb_red_shift, fb_green_shift, fb_blue_shift;
};

struct TaskInfo {
    int32_t pid, parent;
    char name[16];
    char first[16];             // its first argument: for python, which app it's running
    char state;                 // 'r'unning, 'w'aiting, 's'uspended, 'z'ombie
    uint64_t memory;            // bytes
    uint64_t cpu_ms;
};

// ---- windows ----

enum WindowFlag : uint32_t {
    WINDOW_FULLSCREEN = 1,      // covers everything, with no title bar
    WINDOW_DESKTOP = 2,         // the same, but behind every other window
    WINDOW_CURSOR = 4,          // show the mouse pointer (always shown over windows with a title bar)
    WINDOW_GAME_KEYS = 8,       // Event::PRESS and RELEASE as well as KEY
};
constexpr uint32_t SEE_THROUGH = 0xFF000000;
enum WindowState : int64_t { WINDOW_FOCUSED = 1, WINDOW_MINIMIZED = 2, WINDOW_IS_TERMINAL = 4 };
enum WindowAction : int64_t { WINDOW_FOCUS, WINDOW_MINIMIZE, WINDOW_CLOSE };
enum StartKind : int64_t {
    START_FOREGROUND,           // in our terminal; Ctrl+C and typing go to it until it ends
    START_BACKGROUND,           // in our terminal, but typing still goes to us
    START_TERMINAL,             // in a new terminal, which appears once there's text in it
    START_SHELL,                // the same, and the terminal closes when it ends
};

struct WindowSpec {
    int32_t x, y, w, h;         // of the part inside the frame. x and y both negative: anywhere
    uint32_t flags;
    uint32_t title_color, title_text, shadow;
    int32_t title_height, radius;
    int32_t dock;               // WINDOW_DESKTOP: this much at the bottom stays in front of the others,
                                // apart from pixels with SEE_THROUGH in them
    char title[64];
};
static_assert(sizeof(WindowSpec) <= sizeof Message::data);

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
    MSG_READ_EVENT,     // a[0]: timeout in ms, a[1]: only from the terminal? -> a[0]: Event::Type, a[1..3], a[4]: window
    MSG_CLEAR_EVENTS,
    MSG_STARTING,       // a[0]: a child about to run, a[1]: StartKind; data: title for a new terminal
    MSG_WINDOW_OPEN,    // a[0]: id we'd like, or 0; data: WindowSpec -> a[0]: id or an Error, a[1]: shared memory id
    MSG_WINDOW_CHANGE,  // a[0]: id; data: WindowSpec -> a[0]: 0 or an Error, a[1]: new shared memory id if the size changed
    MSG_WINDOW_FLUSH,   // a[0]: id, a[1..4]: x, y, w, h of what's new -> a[0]: 0 or an Error
    MSG_WINDOW_CLOSE,   // a[0]: id
    MSG_WINDOW_NEXT,    // a[0]: id, or 0 to begin -> the next window's, or 0; a[1]: WindowState, a[2]: colour; data: title
    MSG_WINDOW_DO,      // a[0]: id, a[1]: WindowAction. Works on anyone's window
    MSG_MOUSE_WHERE,    // a[0]: window, or 0 for the screen -> a[0], a[1]: position in it

    // to console, from drivers
    MSG_KEY,            // a[0]: key, as typed
    MSG_KEY_HELD,       // a[0]: key without Shift or Ctrl, a[1]: 1 when it goes down, 0 when it comes up
    MSG_MOUSE,          // a[0], a[1]: movement; a[2]: buttons
    MSG_SWITCH_WINDOW,  // Ctrl+Tab or Alt+Tab
    MSG_SERIAL_READY,   // the serial driver wants text. Answered, when there is some, with:
    MSG_SERIAL_TEXT,    // data: text

    // to fat32. All of them -> a[0]: an Error if negative. data: the path.
    MSG_FILE_INFO,      // -> a[1]: size, a[2]: is it a folder?, a[3]: when modified; data: name
    MSG_FILE_NEXT,      // a[0]: position, from 0 -> the same, and a[0]: 1, or 0 at the end; a[4]: next position
    MSG_FILE_READ,      // a[0]: shared memory id, a[1]: offset, a[2]: length -> a[0]: how much there was
    MSG_FILE_WRITE,     // the same, and a[3]: empty it first?   offset -1 is the end
    MSG_FILE_DELETE,
    MSG_FILE_MOVE,      // data: both paths
    MSG_FOLDER_MAKE,
    MSG_FILE_SPACE,     // -> a[1]: bytes in total, a[2]: free
    MSG_DISK_INFO,      // a[0]: which disk, from 0 -> a[0]: 0, or E_NO_DISK after the last; a[1]: bytes, a[2]: DiskUse, from scone.h
    MSG_DISK_FORMAT,    // a[0]: which disk. Only works on an empty one, when there's nowhere to keep files yet

    // to disk, from fat32. a[0]: which disk -> a[0]: 0 or an Error
    MSG_DISK_OPEN,      // -> a[0]: id of the shared memory that data goes through
    MSG_DISK_SIZE,      // -> a[0]: sectors
    MSG_DISK_READ,      // a[1]: first sector, a[2]: how many
    MSG_DISK_WRITE,
    MSG_DISK_FLUSH,
};
