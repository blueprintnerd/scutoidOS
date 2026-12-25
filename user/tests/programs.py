import math, random
from math import sqrt as root, pi
print(root(2), pi, math.floor(-2.5), math.ceil(2.1), math.gcd(12, 18), math.hypot(3, 4))
for v in [0.5, 1, 2, 3.7, 10]:
    print(math.sin(v), math.cos(v), math.exp(v), math.log(v), math.atan2(v, 2))
print(math.log(8, 2), math.radians(180), 1.1 ** 10, 2 ** 0.5, 10.0 ** -3, 0.1 ** 3)
r = [random.randint(1, 6) for _ in range(1000)]
print(min(r), max(r), 0 <= random.random() < 1, random.choice([5]))
x = list(range(20)); random.shuffle(x); print(sorted(x) == list(range(20)))
def primes(n):
    sieve = [True] * (n + 1)
    out = []
    for i in range(2, n + 1):
        if sieve[i]:
            out.append(i)
            for j in range(i * i, n + 1, i):
                sieve[j] = False
    return out
p = primes(2000)
print(len(p), p[-5:])
words = "the quick brown fox jumps over the lazy dog the end".split()
freq = {}
for w in words: freq[w] = freq.get(w, 0) + 1
print(sorted(freq.items(), key=lambda kv: (-kv[1], kv[0]))[:3])
def hanoi(n, a, b, c):
    return 0 if n == 0 else hanoi(n - 1, a, c, b) + 1 + hanoi(n - 1, c, b, a)
print(hanoi(10, "a", "b", "c"))
grid = [[0] * 5 for _ in range(3)]
grid[1][2] = 7
print("\n".join(" ".join(str(c) for c in row) for row in grid))
d = {}
for i in range(5000): d[i] = str(i)
for i in range(0, 5000, 2): del d[i]
print(len(d), d[4999], 4998 in d, sum(len(v) for v in d.values()))
for i in range(5000): d["k" + str(i % 7)] = i
print(len(d), d["k3"])
chain = None
for i in range(200000): chain = [chain]
chain = None
print("freed")
s = ""
for i in range(300): s += chr(97 + i % 26)
print(len(s), s[:30], hash("a") == hash("a"))
