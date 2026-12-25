# Input and output: a guessing game.
import random

secret = random.randint(1, 100)
tries = 0
print("I'm thinking of a number from 1 to 100.")
while True:
    try:
        guess = int(input("Your guess: "))
    except ValueError:
        print("That's not a whole number.")
        continue
    tries += 1
    if guess < secret:
        print("Too low.")
    elif guess > secret:
        print("Too high.")
    else:
        print(f"Got it in {tries} {'try' if tries == 1 else 'tries'}!")
        break
