name = "World"; n = 42; f = 3.14159
print(f"Hello {name}! {n:5d}|{n:<5}|{n:^7}|{n:>5}|{n:05}|{n:+}|{n:x}|{n:#x}|{n:b}|{n:,}")
print(f"{f:.2f} {f:8.3f} {f:.0f} {f:e} {f:.3g} {f:g} {1234567.891:,.2f} {0.256:.1%} {f!r} {name!r:>10}")
print(f"{{literal}} {n + 1} {'nested'} {[1, 2][0]} {name.upper():*^11} {n:{5}} {1e10:g} {1e-7:g} {100000.0:g} {1e6:g}")
print("{} {1}".format(1, 2) if False else "{0} {1} {0}".format("a", "b"), "{:>5}|{:.1f}".format("x", 2.55), "{k}".format(k=3))
s = "  Hello, World  "
print(repr(s.strip()), repr(s.lstrip()), repr(s.rstrip()), s.upper(), s.lower(), s.strip().split(", "), "a b  c".split(), "a,b,,c".split(","), "a b c".split(" ", 1), "a b c d".split(None, 2))
print("hello".replace("l", "L"), "hello".replace("l", "L", 1), "ab".replace("", "-"), "hello".find("l"), "hello".rfind("l"), "hello".find("z"), "hello".count("l"), "hello".index("e"))
print("-".join(["a", "b"]), "hello world".title(), "hELLO".capitalize(), "aBc".swapcase(), "x".ljust(3) + "|", "x".rjust(3), "x".center(4, "*"), "abc".center(6, "*"), "7".zfill(3), "-7".zfill(4))
print("123".isdigit(), "12a".isdigit(), "abc".isalpha(), "ab1".isalnum(), " ".isspace(), "AB".isupper(), "ab".islower(), "".isdigit())
print("abc".startswith("ab"), "abc".endswith(("x", "bc")), "a\nb\n".splitlines(), "k=v=w".partition("="), "abc"[0], "\x41\u0042\101")
print(f"{True} {None} {True:d} {'a' if n else 'b'} {n!s}", f"{-5:05}", f"{-5:>5}", f"{5: d}", f"{'abc':.2}", f"{0.0:.3f}", f"{-0.4:.0f}", f"{0.5:.0f} {1.5:.0f}")
for v in [0.1, 1.1, 1e100, 1.23e-10, 1234.5678, 9007199254740993.0, 0.3, 4.35, 1e23, 2.2250738585072014e-308, 99999999999999.98]:
    print(v, f"{v:.3f}" if v < 1e20 else "", f"{v:.5e}", f"{v:g}", float(repr(v)) == v)
