def t(f):
    try:
        f()
    except Exception as e:
        print(type(e).__name__, e)
t(lambda: 1 / 0)
t(lambda: 1 % 0)
t(lambda: [1][5])
t(lambda: {}["k"])
t(lambda: {}[(1, 2)])
t(lambda: undefined_name)
t(lambda: "a" + 1)
t(lambda: int("abc"))
t(lambda: float("x"))
t(lambda: [].pop())
t(lambda: None.x)
t(lambda: len(5))
t(lambda: {[]: 1})
t(lambda: [1].remove(2))
t(lambda: 1 < "a")
t(lambda: 5())
t(lambda: [x for x in 5])
def unpack(): a, b = 1, 2, 3
def unpack2(): a, b = [1]
def bare(): raise ValueError
def msg(): raise KeyError("x")
def asrt(): assert 1 == 2, "math"
def unb():
    print(later)
    later = 1
t(unpack2); t(bare); t(msg); t(asrt)
try: unb()
except UnboundLocalError: print("unbound")
class MyErr(Exception):
    def __init__(self, code):
        super().__init__(f"code {code}")
        self.code = code
class Sub(MyErr): pass
try:
    raise Sub(7)
except (TypeError, MyErr) as e:
    print("caught", e, e.code, repr(e), e.args)
def fin():
    try:
        return "ret"
    finally:
        print("cleanup")
print(fin())
def nested():
    try:
        try:
            raise ValueError("a")
        except TypeError:
            print("no")
        finally:
            print("f1")
    except ValueError as e:
        print("outer", e)
        try:
            raise
        except ValueError as e2:
            print("again", e2)
    else:
        print("no")
nested()
for i in range(3):
    try:
        if i == 1: continue
        if i == 2: break
        print("i", i)
    finally:
        print("fin", i)
try: pass
except: print("no")
else: print("else")
def deep(n): return deep(n + 1)
try: deep(0)
except RecursionError: print("recursion")
try: [1, 2].index(3)
except LookupError: print("no")
except ValueError: print("ve")
def loop():
    while True:
        try:
            return 1
        finally:
            break
    return 2
print(loop())
l = []
l.append(l)
print(len(l))
