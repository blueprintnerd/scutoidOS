#include "io.h"
#include "scone.h"
#include "sys.h"

// Driver for PS/2 keyboards and mice. init lets it use ports 0x60 to 0x64 and
// interrupts 1 and 12. It turns what they send into messages to the console.

namespace {

Service console = {"console"};

void push_key(int key) {
    Message m;
    m.type = MSG_KEY;
    m.size = 0;
    m.a[0] = key;
    console.send(&m);
}

// For games, which need to know when a key comes up again.
void push_held(int key, bool down) {
    static bool held[KEY_F12 + 1];
    if (!key || held[key] == down) return;      // while it's down, the keyboard keeps repeating it
    held[key] = down;
    Message m;
    m.type = MSG_KEY_HELD;
    m.size = 0;
    m.a[0] = key;
    m.a[1] = down;
    console.send(&m);
}

// ---- PS/2 keyboard (scancode set 1, US layout) ----

const char plain[] = "\0\x1b" "1234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
const char shifted[] = "\0\x1b" "!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
bool shift_left, shift_right, ctrl, alt, caps, extended;

// The key itself, whatever Shift and Ctrl are doing.
int which_key(uint8_t code, bool ext) {
    if (code == 0x1D) return KEY_CTRL;
    if (code == 0x38) return KEY_ALT;
    if (code == 0x2A || code == 0x36) return ext ? 0 : KEY_SHIFT;       // some keys send a fake one first
    if (code >= 0x3B && code <= 0x44) return KEY_F1 + code - 0x3B;
    if (code == 0x57 || code == 0x58) return KEY_F1 + 10 + code - 0x57;
    if (code == 0x4A) return '-';
    if (code == 0x4E) return '+';
    if (!ext) return code < sizeof plain - 1 ? plain[code] : 0;
    switch (code) {
    case 0x48: return KEY_UP;
    case 0x50: return KEY_DOWN;
    case 0x4B: return KEY_LEFT;
    case 0x4D: return KEY_RIGHT;
    case 0x47: return KEY_HOME;
    case 0x4F: return KEY_END;
    case 0x49: return KEY_PAGEUP;
    case 0x51: return KEY_PAGEDOWN;
    case 0x53: return KEY_DELETE;
    case 0x1C: return '\n';
    case 0x35: return '/';
    default: return 0;
    }
}

void keyboard_byte(uint8_t code) {
    if (code == 0xE0) { extended = true; return; }
    bool ext = extended, down = !(code & 0x80);
    extended = false;
    code &= 0x7F;
    int key = which_key(code, ext);
    push_held(key, down);
    if (code == 0x1D) { ctrl = down; return; }
    if (code == 0x38) { alt = down; return; }
    if (!ext && code == 0x2A) { shift_left = down; return; }
    if (!ext && code == 0x36) { shift_right = down; return; }
    if (!down) return;
    if (ext) { if (key) push_key(key); return; }
    if (code == 0x0F && (ctrl || alt)) {
        Message m;
        m.type = MSG_SWITCH_WINDOW;
        m.size = 0;
        console.send(&m);
        return;
    }
    if (code == 0x3A) { caps = !caps; return; }
    if (code == 0x4A) { push_key('-'); return; }
    if (code == 0x4E) { push_key('+'); return; }
    if (code >= sizeof plain - 1) return;
    bool shift = shift_left || shift_right;
    char c = plain[code];
    if (!c) return;
    if (ctrl && c == '\\') { push_key(28); return; }
    if (c >= 'a' && c <= 'z') {
        if (ctrl) { push_key(c - 'a' + 1); return; }
        if (shift != caps) c = static_cast<char>(c - 32);
    } else if (shift) {
        c = shifted[code];
    }
    push_key(c);
}

// ---- PS/2 mouse ----

uint8_t packet[3];
int packet_len;

void mouse_byte(uint8_t b) {
    if (packet_len == 0 && !(b & 0x08)) return;     // out of sync: bit 3 is always set
    packet[packet_len++] = b;
    if (packet_len < 3) return;
    packet_len = 0;
    if (packet[0] & 0xC0) return;                   // overflow
    int dx = packet[1] - ((packet[0] & 0x10) << 4);
    int dy = packet[2] - ((packet[0] & 0x20) << 3);
    Message m;
    m.type = MSG_MOUSE;
    m.size = 0;
    m.a[0] = dx;
    m.a[1] = -dy;
    m.a[2] = packet[0] & 7;
    console.send(&m);
}

// ---- PS/2 controller. Every wait has a limit, as the hardware may be missing. ----

bool wait_write() {
    for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return true;
    return false;
}
int read_data() {
    for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return inb(0x60);
    return -1;
}
void command(uint8_t c) { if (wait_write()) outb(0x64, c); }
void data(uint8_t d) { if (wait_write()) outb(0x60, d); }
void mouse_command(uint8_t c) { command(0xD4); data(c); read_data(); }

void read_pending() {
    for (uint8_t status; (status = inb(0x64)) & 1;) {
        uint8_t b = inb(0x60);
        if (status & 0x20) mouse_byte(b);
        else keyboard_byte(b);
    }
}

}

int main(int, char **) {
    command(0xAD);
    command(0xA7);
    for (int i = 0; i < 64 && (inb(0x64) & 1); i++) inb(0x60);
    command(0x20);
    int config = read_data();
    if (config >= 0) {
        // Interrupts on for both ports, clocks on, translate to scancode set 1.
        command(0x60);
        data(static_cast<uint8_t>((config | 0x43) & ~0x30));
        command(0xAE);
        command(0xA8);
        mouse_command(0xF6);
        mouse_command(0xF4);
        data(0xF4);
        read_data();
    }
    for (;;) {
        // The timeout is only in case an interrupt goes missing.
        Message m;
        sys_recv(ANYONE, &m, 1000);
        read_pending();
    }
}
