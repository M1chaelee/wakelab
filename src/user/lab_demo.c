/*
 * 教学演示：一个消费者先等待、生产者后唤醒，并导出事件轨迹。
 * 对应实验一的观察任务；输出 DEMO before/after 两行状态快照。
 */
#include "lab.h"

void main(int argc, char **argv)
{
    lab_status_view_t st;
    uint32 status = 0;
    char line[160];
    uint32 n;

    int pid = (int)sys_fork();
    lab_require(pid >= 0, "demo fork");

    if (pid == 0) {
        int64 v = sys_lab_consume(0);
        sys_exit(v == 42 ? 0 : 1);
    }

    lab_require(lab_wait_waiters(0, 1, 400) == 0, "demo consumer queued");
    lab_require(lab_view_status(0, &st) == 0, "demo status before");

    n = 0;
    n = lab_buf_puts(line, n, "DEMO before: count=");
    n = lab_buf_puti(line, n, (int64)st.count);
    n = lab_buf_puts(line, n, " waiters=");
    n = lab_buf_puti(line, n, (int64)st.waiters);
    n = lab_buf_puts(line, n, " produced=");
    n = lab_buf_puti(line, n, (int64)st.produced);
    n = lab_buf_puts(line, n, " consumed=");
    n = lab_buf_puti(line, n, (int64)st.consumed);
    n = lab_buf_puts(line, n, "\n");
    sys_write(STDOUT, n, line);

    lab_require(sys_lab_produce(0, 42) == 0, "demo produce");
    lab_require((int)syscall(SYS_wait, &status) == pid, "demo wait");
    lab_require(status == 0, "demo child status");

    lab_require(lab_view_status(0, &st) == 0, "demo status after");
    n = 0;
    n = lab_buf_puts(line, n, "DEMO after: count=");
    n = lab_buf_puti(line, n, (int64)st.count);
    n = lab_buf_puts(line, n, " waiters=");
    n = lab_buf_puti(line, n, (int64)st.waiters);
    n = lab_buf_puts(line, n, " produced=");
    n = lab_buf_puti(line, n, (int64)st.produced);
    n = lab_buf_puts(line, n, " consumed=");
    n = lab_buf_puti(line, n, (int64)st.consumed);
    n = lab_buf_puts(line, n, "\n");
    sys_write(STDOUT, n, line);

    lab_check_cost(&st, 1, 1);
    sys_lab_trace_freeze();
    sys_lab_trace_export();
    sys_exit(0);
}
