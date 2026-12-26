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
helper.crash()
