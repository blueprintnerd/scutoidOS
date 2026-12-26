#pragma once
#include "scone.h"

// Adding a command: make a new .cpp file in user/commands/ containing
//
//     #include "shell.h"
//
//     COMMAND(hello, "say hello to someone") {
//         kprintf("Hello, %s!\n", argc > 1 ? argv[1] : "world");
//     }
//
// and rebuild. There is no list to update. argv[0] is the command's name.
//
// Each command runs in its own process, so if it crashes nothing else does. That
// also means it can't remember anything between runs.

struct Command {
    const char *name, *help;
    void (*run)(int argc, char **argv);
};

#define COMMAND(name_, help_)                                                          \
    static void cmd_##name_(int argc, char **argv);                                    \
    [[gnu::used, gnu::section(".commands")]] alignas(8) static constinit const Command \
        command_##name_ = {#name_, help_, cmd_##name_};                                \
    static void cmd_##name_([[maybe_unused]] int argc, [[maybe_unused]] char **argv)

// Provided by the linker script.
extern "C" const Command commands_start[], commands_end[];
