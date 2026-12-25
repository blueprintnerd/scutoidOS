from scone import *
def t(f):
    try: print(f())
    except Exception as e: print(type(e).__name__ + ":", e)
int x = 5, y
float f = 2
double d = 1.5
bool b = 3
str s = "hi"
char c = 'A', z
print(x, y, f, d, b, s, c, repr(z), type(c), type(x))
x = 7 / 2
print(x)
x += 0.9
print(x)
def bad(): 
    global x
    x = "text"
t(bad); print(x)
def bad2():
    int age = "5"
t(bad2)
c = c + 1; print(c, c + 1, c - 'A', c == 'B', c == 66, c < 'C', c >= 97, "x" + c, c + "x")
c += 1; print(c, ord(c), len(c), isinstance(c, char), isinstance(c, str), isinstance("C", char), {c: 1}["C"], c in "ABC")
x = c; print(x, char(100), char('q'))
t(lambda: char("ab")); t(lambda: char(300))
int add(int a, int b = 10):
    return a + b
void nothing(): pass
bool even(int n): return n % 2 == 0
char next_letter(char q): return q + 1
int broken(): pass
print(add(2, 3), add(2.9), add(b=1, a=True), nothing(), even(4), next_letter('a'))
t(lambda: add("x")); t(broken)
void oops(): return 5
t(oops)
int nums[5]
nums[2] = 9
int more[] = [1.9, 2, 'q' == 'q']
float fs[3] = [1, 2]
char name[5] = "Bob"
print(nums, more, fs, name)
def long():
    char n[3] = "Bob"
t(long)
def outer():
    int n = 0
    def inc():
        nonlocal n
        n += 1.5
        return n
    inc()
    return inc()
print(outer())
def loop():
    int i = 0
    r = [i for i in ["a", "b"]]
    for i in [1.5, 2.5]: pass
    return r, i
print(loop(), [x for x in "ab"], x)
class P:
    int hp = 9.9
print(P.hp)
x: int = 4
def plain(a: int, b: str = "q") -> int: return b
int = 5
print(plain(1), int, x)
del x
for ch in "Hi": print(ch, end=".")
print()
kprintf("%d %5d|%-5s|%c%c %lu %x %s %.2f %%\n", 42, 7, "ab", 'c', c, 99, 255, c, 1.5)
t(lambda: kprintf("%d"))
print(KEY_UP, Event.MOUSE, next_event(0).type == Event.NONE, readline("? "), uptime_ms() >= 0, run_program("shell", ["shell", "-c", "echo"]))
char letter = 'A'
kprintf("%c is %d\n", letter, letter)
