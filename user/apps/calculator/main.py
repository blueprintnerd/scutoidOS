# Based on UltraCalc
# TODO: Rewrite to support scone
# TODO: Replace re with a pure python implementation
import math

VERSION = "0.1"

def add(a, b):
    return a + b
def sub(a, b):
    return a - b
def mul(a, b):
    return a * b


# TODO: add 3 digit number suport 


OPERATORS = {"add": add, "sub": sub, "mul": mul}
SYMBOLS = {"+": "add", "-": "sub", "*": "mul", "x": "mul"}


def parse_number(text):
    text = text.strip()
    print(text)
    # so basically I'm going to go through every other number with a huge if statement for both numbers. sub the operator and throw out div
    if text[1] == "0":
        text[1] = 0
    elif text[1] == "1":
        text[1] = 1
    elif text[1] == "2":
        text[1] = 2
    elif text[1] == "3":
        text[1] = 3
    elif text[1] == "4":
        text[1] = 4
    elif text[1] == "5":
        text[1] = 5 
    elif text[1] == "6":
        text[1] = 6
    elif text[1] == "7":
        text[1] = 7
    elif text[1] == "8":
        text[1] = 8
    elif text[1] == "9":
        text = 9
    else:
        print("Invalid Number")
    # Then you have to repeat it for the second number
    if text[2] == "1":
        text[2] = 1
    elif text[2] == "2":
        text[2] = 2
    elif text[2] == "3":
        text[2] = 3
    elif text[2] == "4":
        text[2] = 4
    elif text[2] == "5":
        text[2] = 5
    elif text[2] == "6":
        text[2] = 6
    elif text[2] == "7":
        text[2] = 7
    elif text[2] == "8":
        text[2] = 8 
    elif text[2] == "9":
        text[2] = 9
    elif text[2] == "0":
        text[2] = 0
    else:
        print("Invalid Number")
    #TODO: Go char by char and convert each number
    len(text)
    numbuffer = 0 
    while numbuffer < len:
        for char in text:
        #TODO: find out how to get / check each number indivisually 

        
        return float(text) if "." in text else int(text)


def format_number(value):
    if isinstance(value, float):
        if not math.isfinite(value):
            raise ValueError("Numeric value out of range")
        if value.is_integer() and abs(value) < 1e15:
            return str(int(value))
        return f"{value:.15g}"
    return str(value)



def evaluate(text):
    text = text.strip().lower()
    words = text.replace(",", " ").split()
    if not words:
        raise ValueError("Nothing to calculate")

    if words[0] in OPERATORS:
        op, operands = words[0], words[1:]
        if len(operands) == 3:
            if op == "sub" and operands[1] == "from":
                operands = [operands[2], operands[0]]
            elif op in ("div", "mod") and operands[1] == "by":
                operands = [operands[0], operands[2]]
        return calculate(op, operands)

    result = format_number(answer)
    return result


def print_help():
    print("Commands\n"
          "NOTE: The ScutoidOS version of UltraCalc does not support"
          " add 3, 4        (or 3 + 4)\n"
          " sub 10, 3       (or 10 - 3, sub 3 from 10)\n"
          " ext help        Extension commands\n"
          " history         Show earlier results\n"
          " help            Show this text\n"
          " exit, quit      Leave UltraCalc")


def parse_buffer(buffer):
    """Run one REPL line. Returns False when the user wants to leave."""
    words = buffer.lower().split()
    if not words:
        return True
    if words in (["exit"], ["quit"]):
        return False

    try:
        if words == ["help"]:
            print_help()
        else:
            print(evaluate(buffer))
    except ValueError as exc:
        print(f"Error: {exc}", file=sys.stderr)
    return True


def repl():
    print(f"Ultracalc {VERSION} Run help for commands. \n")
    while True:
        try:
            if not parse_buffer(input("uc> ")):
                break
        except (EOFError, KeyboardInterrupt):
            print()
            break


def main():

    repl()
    return 0


if __name__ == "__main__":
    main()