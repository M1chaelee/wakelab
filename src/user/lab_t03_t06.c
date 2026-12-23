/*
 * T03：空队列调用 wake_all 合法返回（无等待者时生产者反复通知）
 * T06：重复通知不重复出队；满缓冲区不被覆盖；
 *      真实等待者被摘链后再次通知同一资源，只就绪、消费一次。
 */
#include "lab.h"

static void repeat_notify_after_dequeue(void)
{
    lab_status_view_t before, st;
    uint32 status = 0;

    lab_require(lab_view_status(1, &before) == 0, "T06 repeat status before");

    int pid = (int)sys_fork();
    lab_require(pid >= 0, "T06 repeat fork");
    if (pid == 0) {
        lab_require(sys_lab_consume(1) == 100, "T06 repeat child consume");
        sys_exit(0);
    }

    /* 等真实等待者登记，再通知一次把它摘链 */
    lab_require(lab_wait_waiters(1, 1, 400) == 0, "T06 repeat waiter queued");
    lab_require(sys_lab_produce(1, 100) == 0, "T06 repeat first notify");
    lab_require((int)syscall(SYS_wait, &status) == pid, "T06 repeat wait");
    lab_require(status == 0, "T06 repeat child status");

    lab_require(lab_view_status(1, &st) == 0, "T06 repeat status after");
    lab_require(st.waiters == 0 && st.count == 0, "T06 repeat queue empty");
    lab_require(st.wake_ready == before.wake_ready + 1,
                "T06 repeat exactly one ready");
    lab_check_cost(&st, 52, 1);
    lab_require(st.consumed == 1 && st.produced == 1, "T06 repeat one consume");

    /* 等待者已被摘链：同一资源再通知两次，不得再产生就绪或消费 */
    lab_require(sys_lab_produce(1, 200) == 0, "T06 repeat second notify");
    lab_require(sys_lab_consume(1) == 200, "T06 repeat consume 200");
    lab_require(sys_lab_produce(1, 300) == 0, "T06 repeat third notify");
    lab_require(sys_lab_consume(1) == 300, "T06 repeat consume 300");

    lab_require(lab_view_status(1, &st) == 0, "T06 repeat final status");
    lab_require(st.waiters == 0 && st.count == 0, "T06 repeat final empty");
    lab_require(st.wakes == before.wakes + 3, "T06 repeat three notifications");
    lab_require(st.wake_ready == before.wake_ready + 1,
                "T06 repeat no extra ready");
    lab_require(st.produced == 3 && st.consumed == 3, "T06 repeat counters");
    lab_require(sys_lab_check_queue(1) == 0, "T06 repeat queue structure");

    lab_check_cost(&st, 54, 1);
    fprintf(STDOUT, "T06_REPEAT_OK wake_ready=%d wakes=%d visits=%d\n",
            (int)(st.wake_ready - before.wake_ready),
            (int)(st.wakes - before.wakes),
            (int)(st.waiter_visits - before.waiter_visits));
}

void main(int argc, char **argv)
{
    lab_status_view_t st;

    for (uint32 i = 0; i < 50; i++) {
        lab_require(sys_lab_produce(0, (uint64)i) == 0, "T03 produce");
        lab_require(sys_lab_consume(0) == (int64)i, "T03 consume order");
    }

    lab_require(lab_view_status(0, &st) == 0, "T03 status");
    lab_check_cost(&st, 50, 0);
    fprintf(STDOUT, "T03_OK\n");

    /* 满：第二次生产必须失败，且不覆盖已有数据 */
    lab_require(sys_lab_produce(0, 100) == 0, "T06 fill");
    lab_require(sys_lab_produce(0, 101) == -1, "T06 full reject");
    lab_require(sys_lab_consume(0) == 100, "T06 value preserved");

    lab_require(lab_view_status(0, &st) == 0, "T06 status");
    lab_require(st.produced == 51 && st.consumed == 51 && st.count == 0 && st.waiters == 0,
                "T06 counters");

    for (uint32 ch = 0; ch < 3; ch++)
        lab_require(sys_lab_check_queue(ch) == 0, "T06 queue structure");

    repeat_notify_after_dequeue();

    sys_exit(0);
}
