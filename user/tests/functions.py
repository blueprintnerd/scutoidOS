def f(a, b=2, *args, c, d=4, **kw):
    return (a, b, args, c, d, kw)
print(f(1, c=3), f(1, 2, 3, 4, c=5, e=6), f(*[1, 2], **{"c": 3}))
def counter():
    n = 0
    def inc():
        nonlocal n
        n += 1
        return n
    return inc
c = counter(); c(); print(c(), counter()())
total = 0
def add(x):
    global total
    total += x
add(5); add(6); print(total)
def fib(n): return n if n < 2 else fib(n - 1) + fib(n - 2)
print(fib(15), [fib(i) for i in range(10)])
def deco(fn):
    def wrapper(*a):
        return "<" + fn(*a) + ">"
    return wrapper
@deco
@deco
def hi(n): return "hi " + n
print(hi("x"))
def noreturn(): pass
print(noreturn())
x = "outer"
squares = [x for x in range(3)]
print(x, squares)
def scoped():
    y = 1
    r = [y * z for z in range(3) if z]
    return r, y
print(scoped())
class Animal:
    kind = "animal"
    count = 0
    def __init__(self, name, *rest):
        self.name = name
        Animal.count += 1
    def speak(self): return self.name + " makes a sound"
    def __str__(self): return f"Animal({self.name})"
    def __repr__(self): return "<" + self.name + ">"
class Dog(Animal):
    def __init__(self, name):
        super().__init__(name)
        self.tricks = []
    def speak(self): return super().speak() + ": woof"
    def __len__(self): return len(self.tricks)
    def __eq__(self, o): return isinstance(o, Dog) and self.name == o.name
    def __lt__(self, o): return self.name < o.name
    def __add__(self, o): return Dog(self.name + o.name)
    def __radd__(self, o): return "radd"
    def __getitem__(self, i): return self.tricks[i]
    def __setitem__(self, i, v): self.tricks[i] = v
    def __call__(self, x): return x * 2
    def __contains__(self, x): return x in self.tricks
    def __neg__(self): return "neg"
    def __hash__(self): return hash(self.name)
d = Dog("Rex")
print(d, [d], d.speak(), Animal("Tom").speak(), d.kind, Dog.kind, Animal.count, len(d), bool(d))
d.tricks.append("sit"); d[0] += "!"
print(d[0], "sit!" in d, d == Dog("Rex"), d != Dog("Max"), d + Dog("a"), 1 + d, d(4), -d, sorted([Dog("b"), Dog("a")]))
print(isinstance(d, Animal), isinstance(d, Dog), issubclass(Dog, Animal), type(d) == Dog, type(d).__name__, {d: 1}[Dog("Rex")])
print(hasattr(d, "name"), hasattr(d, "zzz"), getattr(d, "zzz", 7), Dog.speak(d))
m = d.speak; print(m())
class Count:
    def __init__(self, n): self.n = n
    def __iter__(self): return self
    def __next__(self):
        if self.n <= 0: raise StopIteration
        self.n -= 1
        return self.n
print(list(Count(3)), [x for x in Count(2)], sum(Count(4)))
class Box: pass
b = Box(); b.v = 1; b.v += 1; print(b.v); del b.v; print(hasattr(b, "v"))
setattr(b, "w", 3); print(b.w)
class V:
    __slots__ = ()
    limit = 3
    sizes = [limit * 2, limit]
print(V.sizes)
def outer():
    class In:
        def get(self): return secret
    secret = 5
    return In()
print(outer().get())
fs = [lambda i=i: i for i in range(3)]
print([g() for g in fs])
def gen_table(n):
    for i in range(1, n + 1):
        for j in range(1, n + 1):
            if i * j == 6: return i, j
print(gen_table(4))
