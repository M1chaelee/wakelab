/*
 * T07：多轮生产消费（1000 轮）。
 * 数据依次传递，不遗漏、不重复、不串号。
 * 稳态循环关闭逐事件追踪，只保留计数，避免缓冲区溢出影响热路径。
 */
#include "lab.h"

void main(int argc, char **argv)
{
    lab_status_view_t st;

    sys_lab_trace_enable(0);

    for (uint32 i = 0; i < 1000; i++) {
        lab_require(sys_lab_produce(0, (uint64)i) == 0, "T07 produce");
        lab_require(sys_lab_consume(0) == (int64)i, "T07 consume sequence");
    }

    sys_lab_trace_enable(1);
    sys_lab_checkpoint(0x543037, 1000);

    lab_require(lab_view_status(0, &st) == 0, "T07 status");
    lab_require(st.produced == 1000 && st.consumed == 1000, "T07 counters");
    lab_require(st.count == 0 && st.waiters == 0, "T07 empty");
    lab_require(sys_lab_check_queue(0) == 0, "T07 queue structure");

    sys_exit(0);
}
