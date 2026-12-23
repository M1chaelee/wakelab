#include "help.h"
#include "sys.h"

/* Exercise the repaired sleep, wait/reap, and create/read/write paths. */
static void require(int ok)
{
    if (!ok) {
        char message[] = "BASELINE_FAIL\n";
        sys_write(STDERR, sizeof(message) - 1, message);
        sys_exit(1);
    }
}

void main(int argc, char **argv)
{
    for (int round = 0; round < 20; round++) {
        int pid = sys_fork();
        require(pid >= 0);
        if (pid == 0) {
            sys_sleep(1);
            sys_exit(round);
        }
        /* The course raw wait ABI writes a 32-bit status. */
        uint32 status = 0;
        require((int)syscall(SYS_wait, &status) == pid);
        require(status == round);
    }
    require((int)syscall(SYS_wait, 0) == -1);
    require(sys_mkdir("/baseline") == 0);
    require(sys_chdir("/baseline") == 0);
    char value[] = "wake";
    char data[sizeof(value)] = {0};
    int fd = sys_open("./value", OPEN_CREATE | OPEN_READ | OPEN_WRITE);
    require(fd >= 0);
    require(sys_write(fd, sizeof(value), value) == sizeof(value));
    require(sys_close(fd) == 0);
    fd = sys_open("../baseline/value", OPEN_CREATE | OPEN_READ);
    require(fd >= 0);
    require(sys_read(fd, sizeof(data), data) == sizeof(data));
    for (int i = 0; i < sizeof(value); i++)
        require(data[i] == value[i]);
    require(sys_close(fd) == 0);
    require(sys_link("./value", "/baseline-link") == 0);
    require(sys_unlink("./value") == 0);
    fd = sys_open("/baseline-link", OPEN_READ);
    require(fd >= 0);
    require(sys_read(fd, sizeof(data), data) == sizeof(data));
    require(sys_close(fd) == 0);
    require(sys_unlink("/baseline-link") == 0);
    require(sys_chdir("/") == 0);
    require(sys_unlink("/baseline") == 0);
    char message[] = "BASELINE_PASS\n";
    sys_write(STDOUT, sizeof(message) - 1, message);
    sys_exit(0);
}
