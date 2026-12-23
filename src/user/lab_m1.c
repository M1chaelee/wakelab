/*
 * T12：教学错误变体。
 * variant 0：修正版，两消费者一元素的完整路径必须通过。
 * variant 1：过期判断导致丢失唤醒；监督角色检测"有数据但仍有人等待"。
 * variant 2：唤醒后不复查条件；监督角色检测 consumed > produced。
 */
#include "lab.h"

static void fixed_scenario(void)
{
    lab_status_view_t st;
    int pids[2];

    for (int i = 0; i < 2; i++) {
        int pid = (int)sys_fork();
        lab_require(pid >= 0, "M1 fixed fork");
        if (pid == 0) {
            int64 v = sys_lab_consume(0);
            sys_exit((uint32)v);
        }
        pids[i] = pid;
    }

    lab_require(lab_wait_waiters(0, 2, 400) == 0, "M1 fixed both queued");
    lab_require(sys_lab_produce(0, 30) == 0, "M1 fixed produce 1");

    uint32 s1 = 0;
    int w1 = (int)syscall(SYS_wait, &s1);
    lab_require(w1 == pids[0] || w1 == pids[1], "M1 fixed wait 1");
    lab_require(s1 == 30, "M1 fixed exit 1 expected 30");
    lab_require(lab_view_status(0, &st) == 0, "M1 fixed status 1");
    lab_require(st.consumed == 1 && st.count == 0, "M1 fixed one consumed");
    lab_require(st.wake_ready == 2, "M1 fixed wake_all woke both");
    /* 输家可能尚处于 RUNNABLE，轮询等待其重新登记 */
    lab_require(lab_wait_waiters(0, 1, 400) == 0, "M1 fixed loser re-queued");

    lab_require(sys_lab_produce(0, 31) == 0, "M1 fixed produce 2");
    uint32 s2 = 0;
    int w2 = (int)syscall(SYS_wait, &s2);
    lab_require(w2 == pids[0] || w2 == pids[1], "M1 fixed wait 2");
    lab_require(s2 == 31, "M1 fixed exit 2 expected 31");
    lab_require(w2 != w1, "M1 fixed distinct children");

    lab_require(lab_view_status(0, &st) == 0, "M1 fixed status 2");
    lab_require(st.consumed == 2 && st.produced == 2 && st.waiters == 0 && st.count == 0,
                "M1 fixed counters");
    lab_check_cost(&st, 2, 3);
    lab_require(st.wake_ready == 3, "M1 fixed wake_ready total");
    sys_lab_trace_freeze();
    sys_lab_trace_export();
    sys_exit(0);
}

static void stale_scenario(void)
{
    lab_status_view_t st;

    int pid = (int)sys_fork();
    lab_require(pid >= 0, "M1 stale fork");
    if (pid == 0) {
        int64 v = sys_lab_consume(0);
        sys_exit(v == 7 ? 0 : 1);
    }

    /* 让子进程先进入"检查为空 -> 释放条件锁 -> 控制点"窗口 */
    sys_sleep(1);

    /* 生产者此时写入并通知；消费者尚未登记，通知落空 */
    lab_require(sys_lab_produce(0, 7) == 0, "M1 stale produce");

    /* 等子进程完成控制点，按过期判断登记入睡 */
    sys_sleep(5);

    lab_require(lab_view_status(0, &st) == 0, "M1 stale status");
    if (st.count == 1 && st.waiters >= 1) {
        sys_lab_trace_freeze();
        sys_lab_trace_export();
        fprintf(STDOUT, "M1_STALE_DETECTED count=%d waiters=%d\n",
                (int)st.count, (int)st.waiters);
        sys_exit(0);   /* 已取得"有数据但仍睡眠"的证据 */
    }

    fprintf(STDOUT, "M1_STALE_NOT_REPRODUCED count=%d waiters=%d\n",
            (int)st.count, (int)st.waiters);
    sys_exit(1);
}

static void double_consume_scenario(void)
{
    lab_status_view_t st;

    int pa = (int)sys_fork();
    lab_require(pa >= 0, "M1 double fork a");
    if (pa == 0) {
        sys_lab_consume(0);
        sys_exit(0);
    }

    int pb = (int)sys_fork();
    lab_require(pb >= 0, "M1 double fork b");
    if (pb == 0) {
        sys_lab_consume(0);
        sys_exit(0);
    }

    lab_require(lab_wait_waiters(0, 2, 400) == 0, "M1 double both queued");
    lab_require(sys_lab_produce(0, 30) == 0, "M1 double produce");

    uint32 s1 = 0, s2 = 0;
    int w1 = (int)syscall(SYS_wait, &s1);
    int w2 = (int)syscall(SYS_wait, &s2);
    lab_require(w1 > 0 && w2 > 0 && w1 != w2, "M1 double waits");

    lab_require(lab_view_status(0, &st) == 0, "M1 double status");
    if (st.consumed > st.produced) {
        sys_lab_trace_freeze();
        sys_lab_trace_export();
        fprintf(STDOUT, "M1_DOUBLE_CONSUME produced=%d consumed=%d\n",
                (int)st.produced, (int)st.consumed);
        sys_exit(0);   /* 已取得重复消费空缓冲区的证据 */
    }

    fprintf(STDOUT, "M1_DOUBLE_NOT_REPRODUCED produced=%d consumed=%d\n",
            (int)st.produced, (int)st.consumed);
    sys_exit(1);
}

void main(int argc, char **argv)
{
    int64 v = sys_lab_variant();

    if (v == 1)
        stale_scenario();
    else if (v == 2)
        double_consume_scenario();
    else
        fixed_scenario();

    sys_exit(0);
}
