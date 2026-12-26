#pragma once
#include <stddef.h>
#include <stdint.h>

// Run a program. argv shows up in Python as scone.argv. With a name like
// "paint/main.py", it can import the other files in "paint/".
void py_run(const char *name, const char *source, size_t length, int argc, char **argv);
void py_repl();

// The lowest stack address Python may use before it raises RecursionError.
extern uintptr_t py_stack_limit;
