# Buttons, text boxes, layouts, a timer and custom painting.
from qt import *
import math


class Clock(QWidget):
    "A widget that draws itself."

    def __init__(self):
        super().__init__()
        self.setMinimumSize(160, 160)
        self.angle = 0

    def tick(self):
        self.angle += 6
        self.update()

    def paintEvent(self, event):
        p = QPainter(self)
        size = min(self.width(), self.height())
        middle_x = self.width() // 2
        middle_y = self.height() // 2
        r = size // 2 - 4
        p.setBrush("white")
        p.setPen("#3b6ea5")
        p.drawEllipse(middle_x - r, middle_y - r, 2 * r, 2 * r)
        for i in range(12):
            a = math.radians(i * 30)
            p.drawLine(middle_x + math.sin(a) * (r - 8), middle_y - math.cos(a) * (r - 8),
                       middle_x + math.sin(a) * (r - 2), middle_y - math.cos(a) * (r - 2))
        a = math.radians(self.angle)
        p.setPen("red")
        p.drawLine(middle_x, middle_y, middle_x + math.sin(a) * (r - 14), middle_y - math.cos(a) * (r - 14))


class Main(QWidget):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("Not really Qt")
        self.count = 0

        self.greeting = QLabel("Type your name:")
        self.name = QLineEdit()
        self.name.setPlaceholderText("your name")
        self.name.textChanged.connect(self.greet)

        self.counter = QLabel("0")
        self.counter.setScale(2)
        plus = QPushButton("+1")
        minus = QPushButton("-1")
        plus.clicked.connect(lambda: self.add(1))
        minus.clicked.connect(lambda: self.add(-1))
        row = QHBoxLayout()
        row.addWidget(minus)
        row.addWidget(plus)

        self.clock = Clock()
        run = QCheckBox("Run the clock")
        run.toggled.connect(self.run_clock)
        self.timer = QTimer()
        self.timer.timeout.connect(self.clock.tick)
        run.setChecked(True)

        done = QPushButton("Close")
        done.clicked.connect(self.close)

        layout = QVBoxLayout()
        for item in (self.greeting, self.name, self.counter):
            layout.addWidget(item)
        layout.addLayout(row)
        layout.addWidget(run)
        layout.addWidget(self.clock)
        layout.addWidget(done)
        self.setLayout(layout)
        self.resize(320, 430)

    def greet(self, text):
        self.greeting.setText(f"Hello, {text}!" if text else "Type your name:")

    def add(self, n):
        self.count += n
        self.counter.setNum(self.count)

    def run_clock(self, on):
        if on:
            self.timer.start(200)
        else:
            self.timer.stop()


app = QApplication([])
window = Main()
window.show()
app.exec()
print("Counted to", window.count)
