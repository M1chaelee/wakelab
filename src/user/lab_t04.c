/*
 * T04：两个消费者与一个元素。
 * 一次 wake_all 后最多一个成功消费，另一个必须重新等待；
 * 补足第二个数据后两者都能正常退出。
 */
#include "lab.h"

#if LAB_LESSON == 3
#include "lessons/3/probe.h"

static void check_phase(uint64 waiting, uint64 consumed)
{
    lab_require(lesson_probe(0, waiting, consumed) == 0, "L3 valid phase");
    lab_require(lesson_probe(0, waiting + 1, consumed) == -1, "L3 wrong waiters");
    lab_require(lesson_probe(0, waiting, consumed + 1) == -1, "L3 wrong consumed");
}
#endif

void main(int argc, char **argv)
{
    lab_status_view_t st;
    int pids[2];
#if LAB_LESSON == 3
    for (int i = 0; i < 3; i++)
        lab_require(lesson_probe(i, 0, 0) == 0, "L3 initial");
    lab_require(lesson_probe(3, 0, 0) == -1, "L3 invalid channel");
#endif

    for (int i = 0; i < 2; i++) {
        int pid = (int)sys_fork();
        lab_require(pid >= 0, "T04 fork");
        if (pid == 0) {
            int64 v = sys_lab_consume(0);
            sys_exit((uint32)v);
        }
        pids[i] = pid;
    }

    lab_require(lab_wait_waiters(0, 2, 400) == 0, "T04 both queued");
#if LAB_LESSON == 3
    check_phase(2, 0);
#endif
    lab_require(sys_lab_produce(0, 100) == 0, "T04 first produce");

    uint32 s1 = 0;
    int w1 = (int)syscall(SYS_wait, &s1);
    lab_require(w1 == pids[0] || w1 == pids[1], "T04 first wait");
    lab_require(s1 == 100, "T04 exit 1 expected 100");
    lab_require(lab_view_status(0, &st) == 0, "T04 status after first");
    lab_require(st.consumed == 1 && st.count == 0, "T04 one consumed");
    /* wake_all 必须把两个等待者都置为 RUNNABLE；wake_one 只会是 1 */
    lab_require(st.wake_ready == 2, "T04 wake_all woke both waiters");
    /* 输家被唤醒后可能先处于 RUNNABLE、尚未重新登记；轮询等待其回到队列 */
    lab_require(lab_wait_waiters(0, 1, 400) == 0, "T04 loser re-queued");

#if LAB_LESSON == 3
    check_phase(1, 1);
#endif
    lab_require(sys_lab_produce(0, 101) == 0, "T04 second produce");
    uint32 s2 = 0;
    int w2 = (int)syscall(SYS_wait, &s2);
    lab_require(w2 == pids[0] || w2 == pids[1], "T04 second wait");
    lab_require(s2 == 101, "T04 exit 2 expected 101");
    lab_require(w2 != w1, "T04 distinct children");

    lab_require(lab_view_status(0, &st) == 0, "T04 final status");
    lab_require(st.consumed == 2 && st.waiters == 0 && st.count == 0,
                "T04 final counters");
    lab_require(st.wake_ready == 3, "T04 second produce woke the re-queued one");
    lab_require(sys_lab_check_queue(0) == 0, "T04 queue structure");

    lab_check_cost(&st, 2, 3);
#if LAB_LESSON == 3
    check_phase(0, 2);
    fprintf(STDOUT, "L3_PROBE_OK\n");
#endif
    sys_exit(0);
}
