#include "ui.h"
#include "scone.h"

struct Disk {
    const char *diskname;
    const float *size;
    const char *filesystem;
};

static bool disk_widget(const Disk &Disk) {
    kprintf("Finish this function later");
};

int main(int, char**) {
    kprintf("Hello");
};