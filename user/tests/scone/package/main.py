# An app of several files: modules, folders of them, and a data file.
import helper
import shapes.round
import shapes.round as r
import shapes.deep.er
from shapes import square, NAME
from shapes.round import circle as c, PI
from empty import thing
import empty.thing as t2
import math

print(__name__, helper.__name__, helper.twice(4))
print(shapes.round.circle(2), r.circle(2), c(2), PI)
print(square.area(3), NAME, shapes.square.area(4))
print(shapes.deep.er.WHERE, shapes.round is r, thing is t2, thing.X)
print(helper.counter, r.helper.counter)
helper.counter += 1
print(r.helper.counter, math.floor(2.5))


def attempt(f):
    try:
        f()
    except Exception as e:
        print(type(e).__name__, e)


def one():
    import nothing
def two():
    import shapes.nothing
def three():
    from shapes import nothing
def four():
    import helper.inside
def five():
    import broken
def six():
    import shapes.round
    return shapes.round.circle(1)


for f in (one, two, three, four, five, five):
    attempt(f)
print(six())

from scone import app_file, list_apps, list_help
print(repr(app_file("data/words.txt")))
attempt(lambda: app_file("data/none.txt"))
print(list_apps()[0]["name"])
print(list_help())

import fb
from qt import QPixmap
print(fb.image_size("data/tiny.png"))
fb.image(5, 6, "data/tiny.png")
fb.image(5, 6, "data/tiny.png", 30)
fb.image(5.5, 6, "data/tiny.png", -1, 20)
print(QPixmap("data/tiny.png").scaledToWidth(12).height())
attempt(lambda: fb.image(0, 0, "data/none.png"))
attempt(lambda: fb.image(0, 0, "/none.png"))
attempt(lambda: fb.image(0, 0, "data/words.txt"))
attempt(lambda: fb.image(0, 0, 7))
attempt(lambda: fb.image("0", 0, "data/tiny.png"))
print(fb.icon(5, 6.5, "package", 40), fb.icon(5, 6, "nothing", 40))
attempt(lambda: fb.icon(0, 0, 7, 40))
fb.symbol(1, 2, "window", 16, 0)
fb.symbol(1, 2, "mark", 24, 0)
attempt(lambda: fb.symbol(1, 2, "nothing", 16, 0))
fb.font(fb.FONT_DISPLAY, 18)
attempt(lambda: fb.font(9))
helper.crash()
