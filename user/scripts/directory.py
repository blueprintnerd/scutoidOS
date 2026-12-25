from qt import *
from scone import run


class main(QWidget):
    def open_paint(self):
        run("paint")

    def __init__(self):
        super().__init__()
        self.setWindowTitle("Directory")

        layout1 = QVBoxLayout()

        paint = QPushButton("Paint")
        paint.clicked.connect(self.open_paint)
        layout1.addWidget(paint)

        self.setLayout(layout1)


app = QApplication([])
window = main()
window.show()
app.exec()
