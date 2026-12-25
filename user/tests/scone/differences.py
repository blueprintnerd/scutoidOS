import scone
def t(f):
    try: f()
    except Exception as e: print(type(e).__name__ + ":", e)
t(lambda: 2 ** 64)
t(lambda: 9223372036854775807 + 1)
t(lambda: -9223372036854775807 - 1 - 1)
t(lambda: (-9223372036854775807 - 1) // -1)
t(lambda: "a" * 10 ** 12)
t(lambda: [0] * 10 ** 17)
t(lambda: chr(200))
t(lambda: print(1, foo=2))
t(lambda: str.upper())
t(lambda: list.append([], 1))
t(lambda: input())
def f(a): pass
t(f)
t(lambda: f(1, 2))
t(lambda: f(1, b=2))
t(lambda: f(1, a=2))
print("caf\u00e9", len("é"))
scone.run("echo hi there")
print(len(scone.argv), {}.keys())
l = [1]
l.append(l)
print(len(repr(l)) < 500)
class A: pass
a = A(); a.me = a
def broken(n):
    if n: return broken(n - 1)
    return [1, 2][
        9]
broken(2)
