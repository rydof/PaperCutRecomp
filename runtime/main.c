#include <stdio.h>
#include <string.h>

#include "dispatch.h"
#include "kernel.h"
#include "ipc.h"

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--probe")) {
        puts("papercut --probe: layout-only mode");
        puts("main 0x7000000000 build 93a98177f8bc854f");
        puts("furthest milestone: M0/M1 implementation pending");
        return 0;
    }

    char error[256];
    if (!kernel_init(error, sizeof error)) {
        fprintf(stderr, "[kernel] %s\n", error);
        return 1;
    }
    puts("[boot] kernel initialized");
    puts("[boot] furthest milestone: M0 repository and docs only");
    puts("[boot] named blocker: no generated pcgame library/loader entry in this scaffold pass");
    return 0;
}
