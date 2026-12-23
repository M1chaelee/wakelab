/*
 * T08：进程槽位复用与 generation。
 * 子进程真实登记等待队列、被唤醒、退出并被回收；同一实际槽位再次使用时代次递增，
 * 两轮结束后队列均无残留节点。
 */
#include "lab.h"

static uint64 run_child_cycle(uint32 ch, uint64 value, int *child_pid)
{
    uint32 status = 0;

    int pid = (int)sys_fork();
    lab_require(pid >= 0, "T08 fork");
    if (pid == 0) {
        lab_require(sys_lab_consume(ch) == (int64)value, "T08 child consume");
        lab_status_view_t self;
        lab_require(lab_view_status(ch, &self) == 0, "T08 slot");
        sys_exit((sys_lab_generation() << 8) | self.slot);
    }
    *child_pid = pid;

    /* 确认子进程真的进入等待队列后才通知 */
    lab_require(lab_wait_waiters(ch, 1, 400) == 0, "T08 child queued");
    lab_require(sys_lab_produce(ch, value) == 0, "T08 wake child");
    lab_require((int)syscall(SYS_wait, &status) == pid, "T08 wait child");
    lab_require(status > 0, "T08 child generation");
    return status;
}

void main(int argc, char **argv)
{
    lab_status_view_t before, st;
    int pid1, pid2;

    lab_require(lab_view_status(1, &before) == 0, "T08 status before");

    uint64 gen1 = run_child_cycle(1, 11, &pid1);

    lab_require(lab_view_status(1, &st) == 0, "T08 status 1");
    lab_require(st.waiters == 0 && st.count == 0, "T08 clean 1");
    lab_require(st.produced == 1 && st.consumed == 1, "T08 counters 1");
    lab_require(st.wake_ready == before.wake_ready + 1, "T08 ready 1");
    lab_check_cost(&st, 1, 1);
    lab_require(sys_lab_check_queue(1) == 0, "T08 queue 1");

    uint64 gen2 = run_child_cycle(1, 22, &pid2);

    lab_require(pid2 != pid1, "T08 new pid");
    lab_require((gen1 & 255) == (gen2 & 255), "T08 slot identity");
    gen1 >>= 8;
    gen2 >>= 8;
    lab_require(gen1 > 0 && gen2 == gen1 + 1, "T08 same slot generation increments");

    lab_require(lab_view_status(1, &st) == 0, "T08 status 2");
    lab_require(st.waiters == 0 && st.count == 0, "T08 clean 2");
    lab_require(st.produced == 2 && st.consumed == 2, "T08 counters 2");
    lab_require(st.wake_ready == before.wake_ready + 2, "T08 ready 2");
    lab_check_cost(&st, 2, 2);
    for (uint32 ch = 0; ch < 3; ch++)
        lab_require(sys_lab_check_queue(ch) == 0, "T08 queue structure");

    fprintf(STDOUT, "T08_SLOT_REUSE_OK gen1=%d gen2=%d wake_ready=%d visits=%d\n",
            (int)gen1, (int)gen2,
            (int)(st.wake_ready - before.wake_ready),
            (int)(st.waiter_visits - before.waiter_visits));
    sys_exit(0);
}
