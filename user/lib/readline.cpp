#include "scone.h"
#include "sys.h"

static void remember(History *h, const char *line, size_t len) {
    if (!len || (h->count && !strcmp(h->lines[h->count - 1], line))) return;
    auto *copy = static_cast<char *>(kmalloc(len + 1));
    if (!copy) return;
    memcpy(copy, line, len + 1);
    if (h->count == History::MAX) {
        kfree(h->lines[0]);
        memmove(h->lines, h->lines + 1, sizeof(char *) * (History::MAX - 1));
        h->count--;
    }
    h->lines[h->count++] = copy;
}

long readline(const char *prompt, char *buf, size_t cap, History *history,
              void (*complete)(char *buf, size_t cap)) {
    print(prompt);
    size_t len = 0, pos = 0;
    int at = history ? history->count : 0;
    buf[0] = '\0';

    auto back = [](size_t n) { while (n--) print("\b"); };
    // Replace everything after `from` on screen and leave the cursor at `to`.
    auto redraw = [&](size_t from, size_t old_len, size_t to) {
        back(pos - from);
        console_write(buf + from, len - from);
        size_t extra = old_len > len ? old_len - len : 0;
        for (size_t i = 0; i < extra; i++) print(" ");
        back(len + extra - to);
        pos = to;
    };
    auto replace = [&](const char *text) {
        size_t old = len, n = strlen(text);
        if (n >= cap) n = cap - 1;
        if (text != buf) memcpy(buf, text, n);
        buf[n] = '\0';
        len = n;
        redraw(0, old, len);
    };

    for (;;) {
        int k = terminal_key();
        switch (k) {
        case '\n':
            console_write(buf + pos, len - pos);
            print("\n");
            if (history) remember(history, buf, len);
            return static_cast<long>(len);
        case 3:
            sys_pending(N_INTERRUPT);
            interrupt_requested = false;
            print("^C\n");
            return READ_INTERRUPTED;
        case 4:
            if (len) break;
            print("\n");
            return READ_EOF;
        case 12:
            console_clear();
            print(prompt);
            console_write(buf, len);
            back(len - pos);
            break;
        case '\b':
            if (!pos) break;
            memmove(buf + pos - 1, buf + pos, len - pos + 1);
            len--;
            redraw(pos - 1, len + 1, pos - 1);
            break;
        case KEY_DELETE:
            if (pos == len) break;
            memmove(buf + pos, buf + pos + 1, len - pos);
            len--;
            redraw(pos, len + 1, pos);
            break;
        case KEY_LEFT: if (pos) redraw(pos, len, pos - 1); break;
        case KEY_RIGHT: if (pos < len) redraw(pos, len, pos + 1); break;
        case KEY_HOME: case 1: redraw(pos, len, 0); break;
        case KEY_END: case 5: redraw(pos, len, len); break;
        case KEY_UP: if (history && at > 0) replace(history->lines[--at]); break;
        case KEY_DOWN:
            if (history && at < history->count) replace(++at < history->count ? history->lines[at] : "");
            break;
        case '\t':
            if (complete && pos == len) {
                size_t old = len;
                complete(buf, cap);
                len = strlen(buf);
                redraw(pos, old, len);
                break;
            }
            k = ' ';
            [[fallthrough]];
        default:
            if (k < 32 || k > 126) break;
            if (len + 1 >= cap) break;
            memmove(buf + pos + 1, buf + pos, len - pos + 1);
            buf[pos] = static_cast<char>(k);
            len++;
            redraw(pos, len - 1, pos + 1);
            break;
        }
    }
}
