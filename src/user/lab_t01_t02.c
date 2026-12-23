/*
 * T01：生产者先完成写入，消费者无需错误入睡
 * T02：消费者先等待，登记后能被唤醒，返回后条件锁已重新获得
 */
#include "lab.h"

void main(int argc, char **argv)
{
    lab_status_view_t st;
    uint32 status = 0;

    /* T01 */
    lab_require(sys_lab_produce(0, 11) == 0, "T01 produce");
    lab_require(sys_lab_consume(0) == 11, "T01 consume value");
    lab_require(lab_view_status(0, &st) == 0, "T01 status");
    lab_require(st.count == 0 && st.produced == 1 && st.consumed == 1 && st.waiters == 0,
                "T01 counters");

    lab_check_cost(&st, 1, 0);
    fprintf(STDOUT, "T01_OK\n");

    /* T02 */
    int pid = (int)sys_fork();
    lab_require(pid >= 0, "T02 fork");
    if (pid == 0) {
        int64 got = sys_lab_consume(0);
        sys_exit(got == 22 ? 0 : 1);
    }

    lab_require(lab_wait_waiters(0, 1, 400) == 0, "T02 consumer queued");
    lab_require(sys_lab_produce(0, 22) == 0, "T02 produce");
    lab_require((int)syscall(SYS_wait, &status) == pid, "T02 wait pid");
    lab_require(status == 0, "T02 child exit code");

    lab_require(lab_view_status(0, &st) == 0, "T02 final status");
    lab_require(st.count == 0 && st.produced == 2 && st.consumed == 2 && st.waiters == 0,
                "T02 final counters");
    lab_require(sys_lab_check_queue(0) == 0, "T02 queue structure");

    lab_check_cost(&st, 2, 1);
    fprintf(STDOUT, "T02_OK\n");
#if LAB_LESSON == 2
    pid = sys_fork();
    lab_require(pid >= 0, "L2 fork");
    if (pid == 0)
        sys_exit(sys_lab_consume(2) == 77 ? 0 : 1);
    lab_require(sys_lab_consume(0) == 1, "L2 window");
    lab_require(sys_lab_produce(2, 77) == 0, "L2 data");
    lab_require(sys_lab_produce(1, 2) == 0, "L2 ack");
    lab_require((int)syscall(SYS_wait, &status) == pid && !status, "L2 reap");
    lab_require(lab_view_status(2, &st) == 0 && st.produced == 1 &&
                st.consumed == 1 && !st.waiters && !st.count, "L2 final");
    sys_lab_trace_freeze();
    sys_lab_trace_export();
#endif
    sys_exit(0);
}
