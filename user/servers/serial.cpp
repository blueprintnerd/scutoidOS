#include "scone.h"
#include "serial.h"
#include "sys.h"

// Driver for the first serial port: a second way to use the terminal. init lets
// it use ports 0x3F8 to 0x3FF and interrupt 4.

namespace {

Service console = {"console"};

void push_key(int key) {
    Message m;
    m.type = MSG_KEY;
    m.size = 0;
    m.a[0] = key;
    console.send(&m);
}

// Turns a terminal's escape codes into keys.
int serial_state, serial_param;

void serial_byte(char c) {
    if (serial_state == 1) { serial_state = c == '[' || c == 'O' ? 2 : 0; serial_param = 0; return; }
    if (serial_state == 2) {
        if (c >= '0' && c <= '9') { serial_param = c - '0'; return; }
        serial_state = 0;
        switch (c) {
        case 'A': push_key(KEY_UP); break;
        case 'B': push_key(KEY_DOWN); break;
        case 'C': push_key(KEY_RIGHT); break;
        case 'D': push_key(KEY_LEFT); break;
        case 'H': push_key(KEY_HOME); break;
        case 'F': push_key(KEY_END); break;
        case '~': if (serial_param == 3) push_key(KEY_DELETE); break;
        default: break;
        }
        return;
    }
    if (c == '\x1b') { serial_state = 1; return; }
    if (c == '\r') c = '\n';
    if (c == 0x7F) c = '\b';
    push_key(static_cast<unsigned char>(c));
}

void ask_for_text() {
    Message m;
    m.type = MSG_SERIAL_READY;
    m.size = 0;
    console.send(&m);
}

}

int main(int, char **) {
    if (!serial_present()) return 0;
    serial_init();
    outb(SERIAL_INTERRUPT_ENABLE(COM1), 1);
    ask_for_text();
    for (;;) {
        Message m;
        int64_t r = sys_recv(ANYONE, &m, 1000);
        while (inb(SERIAL_LINE_STATUS(COM1)) & 1) serial_byte(static_cast<char>(inb(SERIAL_DATA_PORT(COM1))));
        if (r == 0 && m.type == MSG_SERIAL_TEXT) {
            for (int i = 0; i < m.size; i++) {
                if (m.data[i] == '\n') serial_putc('\r');
                serial_putc(m.data[i]);
            }
            ask_for_text();
        } else if (r == E_TIMEOUT) {
            ask_for_text();         // in case the console was restarted and forgot
        }
    }
}
