# A small imitation of Qt, drawn straight onto the framebuffer with fb.
# Enough of the PyQt names are here for simple programs to look familiar:
#
#   from qt import *
#   app = QApplication([])
#   button = QPushButton("Hi")
#   button.clicked.connect(lambda: print("clicked"))
#   button.show()
#   app.exec()
#
# Tab moves between widgets, Enter or Space presses a button, Esc closes a window.

# It looks like the Scutoid brand kit says, in its light theme.

import fb
import time

COLORS = {
    "black": 0x000000, "white": 0xFFFFFF, "red": 0xE05561, "green": 0x8CC265, "blue": 0x4AA5F0,
    "yellow": 0xE5C07B, "orange": 0xD18F52, "purple": 0xC162DE, "cyan": 0x42B3C2, "gray": 0x808080,
}

WINDOW = 0xFFFFFF
TITLE = 0xD3AC69        # while it's the window in use
TEXT = 0x15201D
FAINT = 0x435550
BORDER = 0x64756F       # of text boxes and checkboxes
FIELD = 0xFFFFFF        # and their insides
BUTTON = 0xD3DFDB
BUTTON_DOWN = 0xCCD8D4
ACCENT = 0x0B3B36       # what's checked
ACCENT_TEXT = 0xFFFFFF
FOCUS = 0x0F766E        # around what the keyboard works on
RADIUS = 4


def color(c):
    if isinstance(c, QColor):
        return c.value
    if isinstance(c, str):
        if c.startswith("#"):
            return int(c[1:], 16)
        if c not in COLORS:
            raise ValueError("unknown colour " + c)
        return COLORS[c]
    return c


class Qt:
    Key_Up = "up"
    Key_Down = "down"
    Key_Left = "left"
    Key_Right = "right"
    Key_Return = "enter"
    Key_Escape = "esc"
    Key_Space = " "
    Key_Backspace = "backspace"
    Key_Tab = "tab"
    LeftButton = 1
    RightButton = 2
    MiddleButton = 4


class QColor:
    def __init__(self, r, g=None, b=None):
        self.value = color(r) if g is None else r << 16 | g << 8 | b

    def red(self): return self.value >> 16 & 255
    def green(self): return self.value >> 8 & 255
    def blue(self): return self.value & 255


class Signal:
    def __init__(self):
        self.slots = []

    def connect(self, slot):
        self.slots.append(slot)

    def disconnect(self, slot):
        self.slots.remove(slot)

    def emit(self, *args):
        for slot in list(self.slots):
            slot(*args)


pyqtSignal = Signal


class QMouseEvent:
    def __init__(self, x, y, button, buttons):
        self._x = x
        self._y = y
        self._button = button
        self._buttons = buttons

    def x(self): return self._x
    def y(self): return self._y
    def button(self): return self._button
    def buttons(self): return self._buttons


class QKeyEvent:
    def __init__(self, key):
        self._key = key

    def key(self): return self._key
    def text(self): return self._key if len(self._key) == 1 else ""


class QPainter:
    "Draws inside a widget starting at the widget's top left corner."

    def __init__(self, widget):
        self.ox, self.oy = widget.origin()
        self.pen = TEXT
        self.brush = None

    def setPen(self, c): self.pen = None if c is None else color(c)
    def setBrush(self, c): self.brush = None if c is None else color(c)

    def fillRect(self, x, y, w, h, c):
        fb.rect(self.ox + x, self.oy + y, w, h, color(c))

    def drawRect(self, x, y, w, h):
        if self.brush is not None:
            fb.rect(self.ox + x, self.oy + y, w, h, self.brush)
        if self.pen is not None:
            fb.frame(self.ox + x, self.oy + y, w, h, self.pen)

    def _box(self, x, y, w, h, radius, fill, line, thick=1):
        "A rounded box with an outline: the outline's colour, with the inside drawn over it."
        x += self.ox
        y += self.oy
        fb.rect(x, y, w, h, line, radius)
        fb.rect(x + thick, y + thick, w - 2 * thick, h - 2 * thick, fill, radius - thick)

    def _ring(self, x, y, w, h, radius):
        "Shows that the keyboard works on this, two pixels away from it."
        self._box(x - 4, y - 4, w + 8, h + 8, radius + 4, WINDOW, FOCUS, 2)

    def drawEllipse(self, x, y, w, h):
        if self.brush is not None:
            fb.ellipse(self.ox + x, self.oy + y, w, h, self.brush)
        if self.pen is not None:
            fb.ellipse(self.ox + x, self.oy + y, w, h, self.pen, False)

    def drawLine(self, x0, y0, x1, y1):
        if self.pen is not None:
            fb.line(self.ox + x0, self.oy + y0, self.ox + x1, self.oy + y1, self.pen)

    def drawPoint(self, x, y):
        if self.pen is not None:
            fb.pixel(self.ox + x, self.oy + y, self.pen)

    def drawText(self, x, y, text, scale=1):
        "x, y is the top left of the text."
        if self.pen is not None:
            fb.text(self.ox + x, self.oy + y, text, self.pen, scale)

    def drawPixmap(self, x, y, *rest):
        "drawPixmap(x, y, pixmap) or drawPixmap(x, y, w, h, pixmap)"
        pixmap = rest[-1]
        w, h = rest[:2] if len(rest) == 3 else (pixmap.width(), pixmap.height())
        fb.image(self.ox + x, self.oy + y, pixmap._name, w, h)

    def end(self):
        pass


class QPixmap:
    "A picture from the app's folder (\"cat.png\") or the disk (\"/cat.png\"). OSError if it can't be loaded."

    def __init__(self, name):
        self._name = name
        self._w, self._h = fb.image_size(name)

    def width(self): return self._w
    def height(self): return self._h
    def isNull(self): return False

    def scaled(self, w, h):
        p = QPixmap(self._name)
        p._w = max(1, int(w))
        p._h = max(1, int(h))
        return p

    def scaledToWidth(self, w): return self.scaled(w, round(self._h * w / self._w))
    def scaledToHeight(self, h): return self.scaled(round(self._w * h / self._h), h)


class QWidget:
    focusable = False
    stretches = True        # takes up spare room in a layout

    def __init__(self, parent=None):
        self._x = 0
        self._y = 0
        self._w = 0
        self._h = 0
        self._min = (0, 0)
        self._title = "scone"
        self._parent = parent
        self._children = []
        self._layout = None
        self._visible = parent is not None
        self._enabled = True
        self._background = None
        # These are only used by the outermost widget, which is the window.
        self._window = 0        # its number in fb
        self._looks = None      # what fb was last told about it
        self._dirty = True
        self._focused = None    # which widget in it gets the keys
        if parent is not None:
            parent._children.append(self)

    # ---- size and place ----
    def x(self): return self._x
    def y(self): return self._y
    def width(self): return self._w
    def height(self): return self._h
    def parent(self): return self._parent

    def move(self, x, y):
        self._x = x
        self._y = y
        self.update()

    def resize(self, w, h):
        self._w = w
        self._h = h
        self._arrange()
        self.update()

    def setGeometry(self, x, y, w, h):
        self._x = x
        self._y = y
        self.resize(w, h)

    def setMinimumSize(self, w, h): self._min = (w, h)

    def setFixedSize(self, w, h):
        self._min = (w, h)
        self.stretches = False
        self.resize(w, h)

    def sizeHint(self):
        w, h = self._layout.sizeHint() if self._layout else (0, 0)
        return max(w, self._min[0]), max(h, self._min[1])

    def origin(self):
        "Where the top left corner is in the window."
        x = 0
        y = 0
        w = self
        while w._parent is not None:
            x += w._x
            y += w._y
            w = w._parent
        return x, y

    def _top(self):
        "The outermost widget."
        w = self
        while w._parent is not None:
            w = w._parent
        return w

    def setLayout(self, layout):
        self._layout = layout
        layout._adopt(self)
        self._arrange()

    def layout(self): return self._layout

    def _arrange(self):
        if self._layout:
            self._layout.place(0, 0, self._w, self._h)

    # ---- appearance ----
    def setWindowTitle(self, title):
        self._title = title
        self.update()

    def windowTitle(self): return self._title

    def setBackground(self, c):
        self._background = color(c)
        self.update()

    def isVisible(self): return self._visible
    def isEnabled(self): return self._enabled

    def setEnabled(self, on):
        self._enabled = on
        self.update()

    def setVisible(self, on):
        if on:
            self.show()
        else:
            self.hide()

    def show(self):
        self._visible = True
        if self._parent is None:
            w, h = self.sizeHint()
            w = max(w, fb.text_width(self._title) + 180)      # room for the title and its buttons
            if self._w < w or self._h < h:
                self.resize(max(w, self._w), max(h, self._h))
            QApplication.current._add_window(self)
        self.update()

    def hide(self):
        self._visible = False
        if self._parent is None:
            QApplication.current._remove_window(self)
        self.update()

    def close(self):
        self.closeEvent(None)
        self.hide()

    def update(self): self._top()._dirty = True

    def setFocus(self):
        self._focused = self            # so show() can find it, if it isn't in a window yet
        self._top()._focused = self
        self.update()

    def hasFocus(self): return self._top()._focused is self

    # ---- override these ----
    def paintEvent(self, event): pass
    def mousePressEvent(self, event): pass
    def mouseReleaseEvent(self, event): pass
    def mouseMoveEvent(self, event): pass
    def keyPressEvent(self, event): pass
    def closeEvent(self, event): pass

    # ---- used by QApplication ----
    def _paint(self, cx, cy, cw, ch):
        # cx, cy, cw, ch: the part of the window we may draw on
        x, y = self.origin()
        right = min(cx + cw, x + self._w)
        bottom = min(cy + ch, y + self._h)
        cx = max(cx, x)
        cy = max(cy, y)
        cw = right - cx
        ch = bottom - cy
        if cw <= 0 or ch <= 0:
            return
        fb.clip(cx, cy, cw, ch)
        if self._background is not None:
            fb.rect(x, y, self._w, self._h, self._background)
        self.paintEvent(None)
        for c in self._children:
            if c._visible:
                c._paint(cx, cy, cw, ch)

    def _at(self, x, y):
        "The deepest visible widget at a point, and the point inside it."
        for c in reversed(self._children):
            if c._visible and c._x <= x < c._x + c._w and c._y <= y < c._y + c._h:
                return c._at(x - c._x, y - c._y)
        return self, x, y

    def _focusables(self):
        out = [self] if self.focusable and self._enabled else []
        for c in self._children:
            if c._visible:
                out += c._focusables()
        return out


class QLabel(QWidget):
    stretches = False

    def __init__(self, text="", parent=None):
        super().__init__(parent)
        self._text = str(text)
        self._color = TEXT
        self._scale = 1
        self._pixmap = None

    def text(self): return self._text

    def setText(self, text):
        self._text = str(text)
        self._pixmap = None
        self.update()

    def pixmap(self): return self._pixmap

    def setPixmap(self, pixmap):
        "Shows a picture instead of text."
        self._pixmap = pixmap
        self.update()

    def setNum(self, n): self.setText(str(n))

    def setColor(self, c):
        self._color = color(c)
        self.update()

    def setScale(self, n):
        "Text size: 1 is normal, 2 is double."
        self._scale = n
        self.update()

    def sizeHint(self):
        if self._pixmap:
            return max(self._pixmap.width(), self._min[0]), max(self._pixmap.height(), self._min[1])
        lines = self._text.split("\n")
        w = fb.text_width(self._text, self._scale)
        return max(w, self._min[0]), max(len(lines) * 16 * self._scale + 4, self._min[1])

    def paintEvent(self, event):
        if self._pixmap:
            QPainter(self).drawPixmap(0, 0, self._pixmap)
            return
        x, y = self.origin()
        fb.text(x, y + 2, self._text, self._color, self._scale)


class QPushButton(QWidget):
    stretches = False
    focusable = True

    def __init__(self, text="", parent=None):
        super().__init__(parent)
        self._text = str(text)
        self._down = False
        self.clicked = Signal()

    def text(self): return self._text

    def setText(self, text):
        self._text = str(text)
        self.update()

    def click(self):
        if self._enabled:
            self.clicked.emit()

    def sizeHint(self):
        fb.font(fb.FONT_BOLD)
        w = fb.text_width(self._text) + 32
        fb.font(fb.FONT_SANS)
        return max(w, self._min[0]), max(40, self._min[1])

    def paintEvent(self, event):
        p = QPainter(self)
        if self.hasFocus() and QApplication.current._keyboard:
            fb.clip()                       # the ring is outside the button
            p._ring(0, 0, self._w, self._h, RADIUS)
        if self._enabled:
            fill = BUTTON_DOWN if self._down else BUTTON
            p._box(0, 0, self._w, self._h, RADIUS, fill, BORDER if self._down else fill)
        else:
            p._box(0, 0, self._w, self._h, RADIUS, WINDOW, BUTTON_DOWN)
        fb.font(fb.FONT_BOLD)
        p.setPen(TEXT if self._enabled else FAINT)
        p.drawText((self._w - fb.text_width(self._text)) // 2, (self._h - 16) // 2, self._text)
        fb.font(fb.FONT_SANS)

    def mousePressEvent(self, event):
        self._down = self._enabled
        self.update()

    def mouseReleaseEvent(self, event):
        was = self._down
        self._down = False
        self.update()
        if was and 0 <= event.x() < self._w and 0 <= event.y() < self._h:
            self.click()

    def keyPressEvent(self, event):
        if event.key() in ("enter", " "):
            self.click()


class QCheckBox(QWidget):
    stretches = False
    focusable = True

    def __init__(self, text="", parent=None):
        super().__init__(parent)
        self._text = str(text)
        self._checked = False
        self.toggled = Signal()

    def isChecked(self): return self._checked

    def setChecked(self, on):
        if on != self._checked:
            self._checked = on
            self.update()
            self.toggled.emit(on)

    def sizeHint(self): return fb.text_width(self._text) + 32, 28

    def paintEvent(self, event):
        p = QPainter(self)
        if self.hasFocus() and QApplication.current._keyboard:
            fb.clip()
            p._ring(0, 4, 20, 20, RADIUS // 2)
        if self._checked:
            p._box(0, 4, 20, 20, RADIUS // 2, ACCENT, ACCENT)
            fb.symbol(p.ox + 2, p.oy + 6, "check", 16, ACCENT_TEXT)
        else:
            p._box(0, 4, 20, 20, RADIUS // 2, FIELD, BORDER)
        p.setPen(TEXT)
        p.drawText(30, 6, self._text)

    def mousePressEvent(self, event): self.setChecked(not self._checked)

    def keyPressEvent(self, event):
        if event.key() in ("enter", " "):
            self.setChecked(not self._checked)


class QLineEdit(QWidget):
    stretches = False
    focusable = True

    def __init__(self, text="", parent=None):
        super().__init__(parent)
        self._text = str(text)
        self._at_char = len(self._text)
        self._hint = ""
        self.textChanged = Signal()
        self.returnPressed = Signal()

    def text(self): return self._text

    def setText(self, text):
        self._text = str(text)
        self._at_char = len(self._text)
        self.update()
        self.textChanged.emit(self._text)

    def clear(self): self.setText("")

    def setPlaceholderText(self, text):
        self._hint = text
        self.update()

    def sizeHint(self): return max(200, self._min[0]), max(40, self._min[1])

    def _first(self):
        "The first visible character, when the text is too long to fit."
        i = 0
        while i < self._at_char and fb.text_width(self._text[i:self._at_char]) > self._w - 24:
            i += 1
        return i

    def paintEvent(self, event):
        p = QPainter(self)
        focus = self.hasFocus()
        p._box(0, 0, self._w, self._h, RADIUS, FIELD, FOCUS if focus else BORDER, 2 if focus else 1)
        y = (self._h - 16) // 2
        p.setPen(TEXT if self._text else FAINT)
        first = self._first()
        p.drawText(12, y, (self._text or self._hint)[first:])
        if focus:
            p.fillRect(12 + fb.text_width(self._text[first:self._at_char]), y, 2, 16, FOCUS)

    def mousePressEvent(self, event):
        # Go to the gap between letters nearest the mouse.
        first = self._first()
        i = first
        while i < len(self._text) and fb.text_width(self._text[first:i + 1]) - 4 < event.x() - 12:
            i += 1
        self._at_char = i
        self.update()

    def keyPressEvent(self, event):
        k = event.key()
        t = self._text
        i = self._at_char
        if k == "enter":
            self.returnPressed.emit()
        elif k == "left":
            self._at_char = max(0, i - 1)
        elif k == "right":
            self._at_char = min(len(t), i + 1)
        elif k == "home":
            self._at_char = 0
        elif k == "end":
            self._at_char = len(t)
        else:
            if k == "backspace" and i > 0:
                self._text = t[:i - 1] + t[i:]
                self._at_char = i - 1
            elif k == "delete" and i < len(t):
                self._text = t[:i] + t[i + 1:]
            elif event.text():
                self._text = t[:i] + event.text() + t[i:]
                self._at_char = i + 1
            if self._text != t:
                self.textChanged.emit(self._text)
        self.update()


class QBoxLayout:
    vertical = True
    stretches = False

    def __init__(self, parent=None):
        self._items = []            # widgets, layouts, or None for a stretch
        self._spacing = 8
        self._margins = (24, 24, 24, 24)
        self._widget = None
        if parent is not None:
            parent.setLayout(self)

    def addWidget(self, widget):
        self._items.append(widget)
        self._changed()

    def addLayout(self, layout):
        layout._margins = (0, 0, 0, 0)
        self._items.append(layout)
        self._changed()

    def addStretch(self):
        self._items.append(None)

    def setSpacing(self, n): self._spacing = n
    def setContentsMargins(self, left, top, right, bottom): self._margins = (left, top, right, bottom)

    def _changed(self):
        if self._widget is not None:
            self._adopt(self._widget)
            self._widget._arrange()

    def _adopt(self, widget):
        self._widget = widget
        for item in self._items:
            if isinstance(item, QBoxLayout):
                item._adopt(widget)
            elif item is not None and item._parent is not widget:
                item._parent = widget
                item._visible = True
                widget._children.append(item)

    def _shown(self):
        return [i for i in self._items if not isinstance(i, QWidget) or i._visible]

    def sizeHint(self):
        along = 0
        across = 0
        items = self._shown()
        for item in items:
            w, h = item.sizeHint() if item is not None else (0, 0)
            along += h if self.vertical else w
            across = max(across, w if self.vertical else h)
        along += self._spacing * max(0, len(items) - 1)
        left, top, right, bottom = self._margins
        if self.vertical:
            return across + left + right, along + top + bottom
        return along + left + right, across + top + bottom

    def place(self, x, y, w, h):
        items = self._shown()
        if not items:
            return
        hint = self.sizeHint()
        spare = max(0, h - hint[1] if self.vertical else w - hint[0])
        greedy = [i for i in items if i is None or i.stretches]
        # With nothing that stretches, a row shares the space and a column stays at the top.
        if not greedy and not self.vertical:
            greedy = [i for i in items if isinstance(i, QWidget)]
        share = spare // len(greedy) if greedy else 0
        left, top, right, bottom = self._margins
        x += left
        y += top
        w -= left + right
        h -= top + bottom
        for item in items:
            iw, ih = item.sizeHint() if item is not None else (0, 0)
            extra = share if [1 for g in greedy if g is item] else 0
            if self.vertical:
                iw = w
                ih += extra
            else:
                ih = h
                iw += extra
            if isinstance(item, QBoxLayout):
                item.place(x, y, iw, ih)
            elif item is not None:
                item.setGeometry(x, y, iw, ih)
            if self.vertical:
                y += ih + self._spacing
            else:
                x += iw + self._spacing


class QVBoxLayout(QBoxLayout):
    pass


class QHBoxLayout(QBoxLayout):
    vertical = False


class QTimer:
    def __init__(self, parent=None):
        self.timeout = Signal()
        self._interval = 0
        self._next = 0
        self._once = False

    def start(self, ms):
        self._interval = ms / 1000
        self._next = time.time() + self._interval
        timers = QApplication.current._timers
        if not self.isActive():
            timers.append(self)

    def stop(self):
        app = QApplication.current
        app._timers = [t for t in app._timers if t is not self]

    def isActive(self):
        return any([t is self for t in QApplication.current._timers])

    def singleShot(ms, slot):
        "Use as QTimer.singleShot(500, function)."
        t = QTimer()
        t._once = True
        t.timeout.connect(slot)
        t.start(ms)


class QApplication:
    current = None

    def __init__(self, args=None):
        QApplication.current = self
        self._windows = []
        self._timers = []
        self._grab = None           # the widget the mouse was pressed on
        self._buttons = 0
        self._keyboard = True       # it was used last, rather than the mouse
        self._running = False

    def exec(self):
        self._running = True
        while self._running and self._windows:
            for w in self._windows:
                if w._dirty:
                    self._paint(w)
            wait = 1.0
            now = time.time()
            for t in self._timers:
                wait = min(wait, t._next - now)
            event = fb.event(max(0, wait))
            # Deal with everything that's waiting before painting again.
            while event:
                for w in self._windows:
                    if w._window == fb.event_window():
                        self._event(w, event)
                        break
                event = fb.event() if self._running and self._windows else None
            now = time.time()
            for t in list(self._timers):
                if now >= t._next:
                    t._next = now + t._interval
                    if t._once:
                        t.stop()
                    t.timeout.emit()
        for w in list(self._windows):
            self._remove_window(w)
        return 0

    exec_ = exec

    def quit(self):
        self._running = False

    # ---- windows ----
    def _add_window(self, w):
        if w._window:
            return
        w._looks = self._look(w)
        w._window = fb.window(*w._looks)
        self._windows.append(w)
        options = w._focusables()
        wanted = [o for o in options if o._focused is o]
        w._focused = wanted[-1] if wanted else options[0] if options else w

    def _remove_window(self, w):
        if not w._window:
            return
        fb.select(w._window)
        fb.close()
        w._window = 0
        self._windows = [other for other in self._windows if other is not w]
        self._grab = None

    def _look(self, w):
        looks = (w._title, w._w, w._h, TITLE)
        return looks + (w._x, w._y) if w._x or w._y else looks

    def _paint(self, w):
        w._dirty = False
        fb.select(w._window)
        if self._look(w) != w._looks:
            w._looks = self._look(w)
            fb.change(*w._looks)
        fb.clip()
        fb.clear(WINDOW)
        w._paint(0, 0, w._w, w._h)
        fb.clip()
        fb.flush()

    # ---- input ----
    def _event(self, w, event):
        if event[0] == "mouse":
            self._mouse(w, event[1], event[2], event[3])
        elif event[0] == "key":
            self._key(w, event[1])
        elif event[0] == "close":
            w.close()

    def _mouse(self, w, x, y, buttons):
        pressed = buttons & ~self._buttons
        released = self._buttons & ~buttons
        self._buttons = buttons
        if pressed:
            self._keyboard = False
            w.update()
            target, tx, ty = w._at(x, y)
            if target._enabled:
                if target.focusable:
                    target.setFocus()
                self._grab = target
                target.mousePressEvent(QMouseEvent(tx, ty, pressed, buttons))
        g = self._grab
        if g is not None:
            gx, gy = g.origin()
            if not pressed and not released:
                g.mouseMoveEvent(QMouseEvent(x - gx, y - gy, 0, buttons))
            if released:
                g.mouseReleaseEvent(QMouseEvent(x - gx, y - gy, released, buttons))
        if not buttons:
            self._grab = None

    def _key(self, w, key):
        self._keyboard = True
        w.update()
        if key == "esc":
            w.close()
        elif key == "tab":
            options = w._focusables()
            at = [i for i, o in enumerate(options) if o is w._focused]
            if options:
                options[(at[0] + 1) % len(options) if at else 0].setFocus()
        else:
            (w._focused or w).keyPressEvent(QKeyEvent(key))
