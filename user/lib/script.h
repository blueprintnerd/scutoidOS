#pragma once

// Python files from user/scripts/, built into the shell and python programs.
struct Script {
    const char *name;
    const char *start, *end;
};
extern "C" const Script scripts_start[], scripts_end[];
const Script *find_script(const char *name);
