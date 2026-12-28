#include "console.h"

// The console server. It owns the screen, the terminals, the windows and the
// input events. Drivers send it keys and mouse movement; programs ask it to
// print, to read events, and to show windows.

Client clients[MAX_CLIENTS];

void Queue::push(const Event &e) {
    if (head != tail) {
        // Merge consecutive mouse moves, so a slow program doesn't fall behind.
        Event &last = events[(head - 1) % SIZE];
        if (last.type == e.type && last.window == e.window
            && ((e.type == Event::MOUSE && last.buttons == e.buttons) || e.type == Event::WINDOWS)) { last = e; return; }
    }
    if (head - tail == SIZE) return;
    events[head++ % SIZE] = e;
}

Client *find_client(int pid) {
    for (Client &c : clients) if (c.pid && c.pid == pid) return &c;
    return nullptr;
}

Client *client_of(int pid) {
    if (Client *c = find_client(pid)) return c;
    if (syscall(SYS_WATCH, static_cast<uint64_t>(pid)) < 0) return nullptr;
    for (Client &c : clients) {
        if (c.pid) continue;
        c = {};
        c.pid = pid;
        c.terminal = main_terminal;
        return &c;
    }
    return nullptr;
}

namespace {

// ---- text for the serial driver ----

constexpr unsigned SERIAL_BUFFER = 32768;
char serial_text[SERIAL_BUFFER];
unsigned serial_head, serial_tail;
int serial_pid;             // the driver, if it's waiting for text
int serial_driver;          // the driver, once it has asked
int writers[16];            // programs whose writes we answer once there's room
int writer_count;

void serve_serial() {
    if (serial_pid && serial_head != serial_tail) {
        Message m;
        m.type = MSG_SERIAL_TEXT;
        unsigned n = 0;
        while (n < sizeof m.data && serial_tail + n != serial_head) {
            m.data[n] = serial_text[(serial_tail + n) % SERIAL_BUFFER];
            n++;
        }
        m.size = static_cast<int32_t>(n);
        int64_t r = sys_reply(serial_pid, &m);
        if (r == 0) { serial_tail += n; serial_pid = 0; }
        else if (r == E_DEAD) serial_pid = serial_driver = 0;
        // Otherwise it's busy sending us a key: try again after taking that.
    }
    // Writing faster than the serial port can keep up means waiting for it.
    if (!serial_driver || serial_head - serial_tail < SERIAL_BUFFER / 2) {
        Message m;
        m.type = MSG_WRITE;
        m.size = 0;
        while (writer_count) sys_reply(writers[--writer_count], &m);
    }
}

// ---- programs ----

void write_text(Message &m) {
    Client *c = client_of(m.from);
    Terminal *t = c ? c->terminal : main_terminal;
    terminal_write(t, m.data, m.size);
    if (t != main_terminal || writer_count == 16) sys_reply(m.from, &m);
    else writers[writer_count++] = m.from;
}

// A program is about to start another one.
void starting(Message &m) {
    Client *parent = client_of(m.from), *child = client_of(static_cast<int>(m.a[0]));
    if (!parent || !child) return;
    Terminal *t = parent->terminal;
    child->starter = parent->pid;
    if (m.a[1] == START_TERMINAL || m.a[1] == START_SHELL) {
        m.data[static_cast<size_t>(m.size) < sizeof m.data ? m.size : sizeof m.data - 1] = '\0';
        t = terminal_open(m.data);
        if (t != main_terminal) {
            t->leader = t->foreground = child->pid;
            t->closes_itself = m.a[1] == START_SHELL;
        }
    } else if (m.a[1] == START_FOREGROUND && (!t->foreground || t->foreground == parent->pid)) {
        t->foreground = child->pid;
        t->by_default = false;
    }
    child->terminal = t;
}

void client_ended(Client *c) {
    Terminal *t = c->terminal;
    windows_close_all(c->pid);
    int pid = c->pid, starter = c->starter;
    c->pid = 0;
    if (t->leader == pid) t->leader = 0;
    if (t->foreground == pid) t->foreground = find_client(starter) && find_client(starter)->terminal == t ? starter : 0;
    terminal_check(t);
}

// Answer programs that are waiting for an event, if there's one for them or their time is up.
void serve_readers() {
    uint64_t now = uptime_ms();
    for (Client &c : clients) {
        if (!c.pid || !c.reading) continue;
        Terminal *t = c.terminal;
        Queue *q = nullptr;
        if (!c.terminal_only && has_window(&c)) q = &c.events;
        else {
            // After a restart we don't know who's who. The shell has been there the longest.
            if (!t->foreground || (t->by_default && c.pid < t->foreground)) {
                t->foreground = t->leader = c.pid;
                t->by_default = true;
            }
            if (t->foreground == c.pid) q = &t->keys;
        }
        Message m;
        m.size = 0;
        m.type = MSG_READ_EVENT;
        m.a[0] = Event::NONE;
        bool found = q && !q->empty();
        if (found) {
            const Event &e = q->events[q->tail % Queue::SIZE];
            m.a[0] = e.type;
            m.a[1] = e.type == Event::MOUSE ? e.x : e.key;
            m.a[2] = e.y;
            m.a[3] = e.buttons;
            m.a[4] = e.window;
        } else if (now < c.deadline) continue;
        // If the reader has gone, the event stays for the next one.
        if (sys_reply(c.pid, &m) == 0 && found) q->tail++;
        c.reading = false;
    }
}

// ---- keys being held down, for the window with the keyboard if it asked to know ----

int held[16], held_count, held_window;

void send_held(Event::Type type, int key) {
    Window *w = find_window(held_window);
    if (Client *c = w ? find_client(w->owner) : nullptr) c->events.push({type, key, 0, 0, 0, held_window});
}

void key_held(int key, bool down) {
    int i = 0;
    while (i < held_count && held[i] != key) i++;
    if (!down && i < held_count) {
        send_held(Event::RELEASE, key);
        held[i] = held[--held_count];
    } else if (down && i == held_count && i < 16 && focused && focused->spec.flags & WINDOW_GAME_KEYS) {
        held_window = focused->id;
        held[held_count++] = key;
        send_held(Event::PRESS, key);
    }
}

// Once another window has the keyboard, the first one won't hear about keys coming up.
void check_held() {
    if (!held_count || (focused && focused->id == held_window)) return;
    while (held_count) send_held(Event::RELEASE, held[--held_count]);
}

bool get_spec(const Message &m, WindowSpec *s) {
    if (m.size != sizeof *s) return false;
    memcpy(s, m.data, sizeof *s);
    return true;
}

void handle(Message &m) {
    bool answer = true;
    int from = m.from;
    switch (m.type) {
    case MSG_NOTIFY:
        answer = from != KERNEL_PID;        // anyone can send a message that looks like this
        if (!answer && m.a[0] & N_ENDED)
            for (Client &c : clients) if (c.pid && syscall(SYS_WATCH, static_cast<uint64_t>(c.pid)) == E_DEAD) client_ended(&c);
        break;

    // from programs
    case MSG_WRITE: write_text(m); return;
    case MSG_READ_EVENT: {
        Client *c = client_of(from);
        if (!c) break;
        c->reading = true;
        c->terminal_only = m.a[1];
        c->deadline = uptime_ms() + static_cast<uint64_t>(m.a[0] < 0 ? 0 : m.a[0]);
        if (!c->terminal_only) show_unshown(from);
        if (m.a[0] > 0 && (c->terminal_only || !has_window(c))) terminal_show(c->terminal);
        return;
    }
    case MSG_CLEAR_EVENTS:
        if (Client *c = client_of(from)) {
            c->events.tail = c->events.head;
            if (c->terminal->foreground == from) c->terminal->keys.tail = c->terminal->keys.head;
        }
        break;
    case MSG_STARTING: starting(m); break;
    case MSG_WINDOW_OPEN: {
        WindowSpec s;
        Client *c = client_of(from);
        m.a[1] = 0;
        m.a[0] = c && get_spec(m, &s) ? window_open(c, static_cast<int>(m.a[0]), s, &m.a[1]) : int64_t{E_INVALID};
        break;
    }
    case MSG_WINDOW_CHANGE: {
        WindowSpec s;
        m.a[1] = 0;
        m.a[0] = get_spec(m, &s) ? window_change(from, static_cast<int>(m.a[0]), s, &m.a[1]) : int64_t{E_INVALID};
        break;
    }
    case MSG_WINDOW_FLUSH: {
        // Within a range that adding to can't overflow.
        auto n = [&](int i) { return static_cast<int>(m.a[i] < 0 ? 0 : m.a[i] > 100000 ? 100000 : m.a[i]); };
        m.a[0] = window_flush(from, static_cast<int>(m.a[0]), {n(1), n(2), n(3), n(4)});
        break;
    }
    case MSG_WINDOW_CLOSE: {
        Window *w = find_window(static_cast<int>(m.a[0]));
        if (w && w->owner == from) window_close(w);
        break;
    }
    case MSG_WINDOW_NEXT: {
        Window *w = next_window_after(static_cast<int>(m.a[0]));
        m.a[0] = w ? w->id : 0;
        m.size = 0;
        if (!w) break;
        m.a[1] = (w == focused ? int64_t{WINDOW_FOCUSED} : 0) | (w->minimized ? int64_t{WINDOW_MINIMIZED} : 0) | (w->terminal ? int64_t{WINDOW_IS_TERMINAL} : 0);
        m.a[2] = w->spec.title_color;
        m.size = sizeof w->spec.title;
        memcpy(m.data, w->spec.title, sizeof w->spec.title);
        break;
    }
    case MSG_WINDOW_DO:
        if (Window *w = find_window(static_cast<int>(m.a[0]))) window_action(w, m.a[1]);
        break;
    case MSG_MOUSE_WHERE: mouse_where(static_cast<int>(m.a[0]), &m.a[0], &m.a[1]); break;

    // from drivers
    case MSG_KEY: {
        answer = false;
        int key = static_cast<int>(m.a[0]);
        // The serial port is another way to use the main terminal, whatever is on the screen.
        if (from == serial_driver || !focused || focused->terminal) {
            terminal_key(from == serial_driver || !focused ? main_terminal : focused->terminal, key);
            break;
        }
        if (key == 28) { syscall(SYS_KILL, static_cast<uint64_t>(focused->owner)); break; }     // Ctrl+backslash
        if (key == 3) sys_notify(focused->owner, N_INTERRUPT);
        if (Client *c = find_client(focused->owner)) c->events.push({Event::KEY, key, 0, 0, 0, focused->id});
        break;
    }
    case MSG_KEY_HELD:
        answer = false;
        key_held(static_cast<int>(m.a[0]), m.a[1]);
        break;
    case MSG_SWITCH_WINDOW:
        answer = false;
        switch_window();
        break;
    case MSG_MOUSE: {
        answer = false;
        auto n = [&](int i) { return static_cast<int>(m.a[i] < -10000 ? -10000 : m.a[i] > 10000 ? 10000 : m.a[i]); };
        mouse_moved(n(0), n(1), static_cast<int>(m.a[2] & 7));
        break;
    }
    case MSG_SERIAL_READY:
        answer = false;
        serial_pid = serial_driver = from;
        break;
    default: break;
    }
    if (answer) sys_reply(from, &m);
}

constexpr uint64_t FRAME = 16;          // draw at most this often, in ms
uint64_t last_drawn;

// How long until something needs doing even if no message comes.
int64_t next_timeout() {
    uint64_t now = uptime_ms(), wait = 1000000;
    auto by = [&](uint64_t when) { uint64_t t = when > now ? when - now : 0; if (t < wait) wait = t; };
    bool changed = screen_changed();
    for (Terminal &t : terminals) if (t.used && t.dirty && t.window) changed = true;
    if (changed) by(last_drawn + FRAME);
    for (Client &c : clients) if (c.pid && c.reading) by(c.deadline);
    if (serial_pid && serial_head != serial_tail && wait > 4) wait = 4;
    return static_cast<int64_t>(wait);
}

}

void serial_add(char c) {
    if (serial_head - serial_tail == SERIAL_BUFFER) serial_tail++;      // drop the oldest
    serial_text[serial_head++ % SERIAL_BUFFER] = c;
}

int main(int, char **) {
    windows_start();
    terminals_start();
    for (;;) {
        Message m;
        if (sys_recv(ANYONE, &m, next_timeout()) == 0) handle(m);
        check_held();
        serve_readers();
        serve_serial();
        if (uint64_t now = uptime_ms(); now - last_drawn >= FRAME && update_screen()) last_drawn = now;
    }
}
