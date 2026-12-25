print("hello", 1, 2.5, None, True, sep="-", end="!\n")
print(7 // 2, -7 // 2, 7 % 3, -7 % 3, 7 % -3, 7 / 2, 2 ** 10, 2 ** -1, 1e16, 1e15, 1e-5, 0.0001)
print(0.1 + 0.2, 1 / 3, 2 / 3, 100.0, 1.5e300 * 1e10, -0.0, 5e-324, 1.7976931348623157e308, 123456789.123)
print(7.5 // 2, -7.5 // 2, 7.5 % 2, -7.5 % 2, 7.5 % -2, 2.0 ** 0.5, 10 ** 15)
print(1 < 2 < 3, 1 < 3 < 2, 1 == 1.0, "a" < "b", [1, 2] < [1, 3], (1,) == (1,), not 1)
print(5 & 3, 5 | 3, 5 ^ 3, ~5, 1 << 10, -16 >> 2, True + True, True & False)
print(0x1F, 0b101, 0o17, 1_000_000, int("ff", 16), int(" -42 "), int(3.9), int(-3.9), float("1e3"))
print("it's", repr("it's"), repr('a"b'), repr("a\n\t\\"), '''multi
line''', "a" "b", r"\n")
a, b = 1, 2
a, b = b, a
(c, d), e = [3, 4], 5
print(a, b, c, d, e)
x = y = 3
x += 2; y *= 4
print(x, y, x if x > y else y)
print([1, 2, 3][-1], "hello"[1:4], "hello"[::-1], [1, 2, 3, 4, 5][::2], "hello"[-3:], (1, 2, 3)[:2], [1,2,3][5:], "abc"[2:0:-1])
print([i * i for i in range(5) if i % 2 == 0], {i: i * 2 for i in range(3)}, [(i, j) for i in range(2) for j in range(2)])
print({1, 2} | {3}, {1, 2, 3} & {2, 3}, {1, 2} - {1}, len({1, 1, 2}), 2 in {1, 2}, set())
print(3 in [1, 2, 3], 4 not in [1], "ell" in "hello", None is None, 1 is not None)
d = {"a": 1, "b": [1, 2], (1, 2): "t", 1: "one"}
d["c"] = {"n": None}
print(d, len(d), d.get("zz"), d.get("zz", 9), "a" in d, d[1.0], d[(1, 2)])
del d["a"]
print(list(d.keys()), list(d.values()), d.pop("b"), d.setdefault("q", 5), sorted({"z": 1, "y": 2}))
for k, v in {"x": 1, "y": 2}.items():
    print(k, v)
i = 0
while True:
    i += 1
    if i == 2: continue
    if i > 4: break
    print(i, end=" ")
else:
    print("never")
print()
for i in range(3):
    pass
else:
    print("for-else", i)
l = [3, 1, 2]
l.append(5); l.extend([7, 6]); l.insert(0, 9); l.sort()
print(l, l.pop(), l.pop(0), l.index(5), l.count(3)); l.reverse(); print(l)
l += (1, 2); m = l; m.append(0); print(l, l == m, l is m, l[:] is l)
l.remove(1); print(l, [0] * 3, "ab" * 3, [1] + [2])
print(sorted(["b", "A", "c"], key=str.lower), sorted([3, 1, 2], reverse=True), sorted([(1, "b"), (1, "a"), (0, "c")], key=lambda t: t[0], reverse=True))
print(min(3, 1, 2), max([4, 9, 2]), max("apple", "fig", key=len), min([], default=0), sum([1, 2, 3]), sum([0.1] * 10), sum([1.5, 2], 1))
print(list(zip([1, 2, 3], "ab")), list(enumerate("ab", start=1)), list(map(lambda x, y: x + y, [1, 2], [3, 4])), list(filter(None, [0, 1, 2])), list(reversed([1, 2])))
print(any([0, 1]), all([1, 0]), any([]), all([]), abs(-3), abs(-2.5), divmod(17, 5), divmod(-17, 5), pow(3, 4), pow(3, 200, 1000000007))
print(ord("a"), chr(98), hex(255), bin(5), oct(8), hex(-255))
print(round(2.5), round(3.5), round(-2.5), round(2.675, 2), round(1.005, 2), round(1234, -2), round(0.49999999999999994), round(1.25, 1))
print(type(1), type("s"), type(None), type(1) == int, isinstance(True, int), isinstance(1, (str, float)), type([]) is list)
print(list(range(10, 0, -3)), range(3), range(1, 10, 2), len(range(0, 10, 3)), 5 in range(0, 10, 5), range(5)[2])
print("%d %s %5.2f|%-5s|%05d|%x|%%|%r" % (3, "x", 3.14159, "ab", 42, 255, "q"), "%s" % 5)
print((1,), (), [], {}, ((1, 2), [3]), "é")
print(str(1) + str(2.0), bool(""), bool([0]), list("abc"), tuple([1, 2]), dict([("a", 1)], b=2))
if x:
    if not y: print("no")
    elif x == 5: print("yes")
    else: print("else")
assert x == 5, "bad"
print(1 if False else 2 if False else 3, (lambda: 5)(), (lambda *a, **k: (a, k))(1, z=2))
n: int = 5
print(n, [
    1,
    2,  # comment
], 1 +
      2 if True else 0) if False else print("cont" + \
  "inued")
print([[1, 2], [3]][0][1], {"a": {"b": 3}}["a"]["b"], -2 ** 2, 2 ** 3 ** 2, not True or True, 1 or 2, 0 or "x", 0 and 1)
x = [1, 2, 3]; x[1] += 10; print(x); del x[0]; print(x)
print(float("inf"), float("-inf"), float("nan"), 1e400, 3.0 == 3, 1e22, 1e21, 123456789012345678)
