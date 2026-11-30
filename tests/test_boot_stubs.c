#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "runtime/rt.h"

static Cpu cpu = {.x = {0x11, 0x22, 0x33, 0x44}, .sp = 0x55, .pc = 0x66};
static int crash_install_count;

Cpu *kernel_current_cpu(void) { return &cpu; }
void plat_crash_handler_install(void) { crash_install_count++; }

int main(void) {
    crash_handler_install();
    assert(crash_install_count == 1);

    int fds[2];
    assert(pipe(fds) == 0);
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        close(fds[0]);
        assert(dup2(fds[1], STDERR_FILENO) == STDERR_FILENO);
        close(fds[1]);
        rt_fault_report("SIGSEGV", 0, 0x1234, 0x5678);
    }
    close(fds[1]);
    char output[2048] = {0};
    // Drain until EOF; closing the read end early makes the child die from SIGPIPE instead of SIGABRT.
    size_t used = 0;
    ssize_t size = 0;
    while (used < sizeof output - 1 && (size = read(fds[0], output + used, sizeof output - 1 - used)) > 0)
        used += (size_t)size;
    assert(size == 0);
    close(fds[0]);
    int status;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    assert(strstr(output, "fault=SIGSEGV addr=0 host_pc=1234 host_lr=5678") != NULL);
    assert(strstr(output, "guest_pc=66 x0=11 x1=22 x2=33 x3=44") != NULL);
    puts("test_boot_stubs: OK");
    return 0;
}
