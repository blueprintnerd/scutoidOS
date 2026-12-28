# A tour of scone's Python: a short maths quiz.
# Type "example" to play it, or "cat example" to read it.
from scone import *
import random

# ---- variables ----
int rounds = 5
int scores[rounds]      
char grades[] = "FDCBA"         
str player = input("Your name: ") or "Player"


# ---- a class ----
class Question:
    def __init__(self, level):
        self.a = random.randint(1, 5 * level)
        self.b = random.randint(1, 5 * level)
        self.sign = random.choice(["+", "-", "*"])

    def answer(self):
        if self.sign == "+":
            return self.a + self.b
        elif self.sign == "-":
            return self.a - self.b
        return self.a * self.b

    def __str__(self):
        return f"{self.a} {self.sign} {self.b}"


# ---- functions ----
def ask_number(question):       # an ordinary Python function
    while True:
        try:
            return int(input(question))
        except ValueError:
            print("  Please type a whole number.")


int points(int milliseconds):   # a C-style one: takes an int and returns an int
    return max(1, 10 - milliseconds / 1000)


char grade(int total):
    return grades[min(4, total // 10)]


void draw_chart():
    int width = 80, left = 60, bottom = gfx_height() - 100
    gfx_rect(0, 0, gfx_width(), gfx_height(), 0, 0xE9EFED)
    str title = f"{player}: {sum(scores)} points"
    gfx_font(FONT_DISPLAY, 36)
    gfx_text(left, 40, title, len(title), 0x0B3B36, 1)
    gfx_font(FONT_SANS)
    for i, score in enumerate(scores):
        int x = left + i * (width + 20), tall = score * 40
        gfx_rect(x, bottom - tall, width, tall, 4, 0x0F766E)
        gfx_text(x + 30, bottom + 10, str(score), 2, 0x15201D, 2)
    gfx_text(left, bottom + 60, "Press any key", 13, 0x435550, 1)
    gfx_flush()


# ---- the game ----
kprintf("Hi %s! %d questions. Faster answers score more.\n\n", player, rounds)
for i in range(rounds):
    question = Question(i + 1)              # they get harder
    int start = uptime_ms()
    if ask_number(f"{i + 1}) {question} = ") == question.answer():
        scores[i] = points(uptime_ms() - start)
        print(f"  Right! +{scores[i]}")
    else:
        print("  No, it's", question.answer())

int total = sum(scores)
kprintf("\n%s scored %d. Grade: %c\n", player, total, grade(total))

if input("See a chart? (y/n) ").lower().startswith("y"):
    if gfx_begin():
        draw_chart()
        read_key()
        gfx_end()
