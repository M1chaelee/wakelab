/*
 * T05：两个资源队列相互隔离。
 * 唤醒队列 1 不改变队列 0 的等待者状态。
 */
#include "lab.h"

void main(int argc, char **argv)
{
    lab_status_view_t st;
    uint32 status = 0;

    int p0 = (int)sys_fork();
    lab_require(p0 >= 0, "T05 fork ch0");
    if (p0 == 0) {
        int64 v = sys_lab_consume(0);
        sys_exit(v == 500 ? 0 : 1);
    }

    int p1 = (int)sys_fork();
    lab_require(p1 >= 0, "T05 fork ch1");
    if (p1 == 0) {
        int64 v = sys_lab_consume(1);
        sys_exit(v == 600 ? 0 : 1);
    }

    lab_require(lab_wait_waiters(0, 1, 400) == 0, "T05 ch0 queued");
    lab_require(lab_wait_waiters(1, 1, 400) == 0, "T05 ch1 queued");

    /* 只通知队列 1 */
    lab_require(sys_lab_produce(1, 600) == 0, "T05 produce ch1");

    /* 立即读取队列 0：若错误实现唤醒了队列 0 的等待者，
     * 它已被摘链但尚未运行；此刻 waiters 会变成 0。 */
    lab_require(lab_view_status(0, &st) == 0, "T05 ch0 immediate status");
    lab_require(st.waiters == 1 && st.consumed == 0 && st.wake_ready == 1,
                "T05 ch0 not woken by q1");

    lab_require((int)syscall(SYS_wait, &status) == p1, "T05 wait ch1 child");
    lab_require(status == 0, "T05 ch1 child value");

    lab_require(lab_view_status(0, &st) == 0, "T05 ch0 status");
    lab_require(st.waiters == 1 && st.consumed == 0 && st.wake_ready == 1, "T05 ch0 untouched");
    lab_require(lab_view_status(1, &st) == 0, "T05 ch1 status");
    lab_require(st.waiters == 0 && st.consumed == 1, "T05 ch1 consumed");

    /* 再通知队列 0 */
    lab_require(sys_lab_produce(0, 500) == 0, "T05 produce ch0");
    lab_require((int)syscall(SYS_wait, &status) == p0, "T05 wait ch0 child");
    lab_require(status == 0, "T05 ch0 child value");

    lab_require(lab_view_status(0, &st) == 0, "T05 final");
    lab_check_cost(&st, 2, 2);
    lab_require(sys_lab_check_queue(0) == 0, "T05 queue 0");
    lab_require(sys_lab_check_queue(1) == 0, "T05 queue 1");

    sys_exit(0);
}
