/*
 * T09：重复进入等待被明确拒绝且不破坏队列。
 * 内核启动自检输出 WAITQ_SELFTEST_OK（check_lab 每次启动统一校验）；
 * 本程序在正常操作前后检查队列结构，并记录检查点事件。
 */
#include "lab.h"

void main(int argc, char **argv)
{
    lab_status_view_t st;

    for (uint32 ch = 0; ch < 3; ch++)
        lab_require(sys_lab_check_queue(ch) == 0, "T09 boot queue clean");

    lab_require(sys_lab_produce(0, 1) == 0, "T09 produce");
    lab_require(sys_lab_consume(0) == 1, "T09 consume");
    lab_require(sys_lab_check_queue(0) == 0, "T09 queue clean after use");

    lab_require(lab_view_status(0, &st) == 0, "T09 status");
    lab_require(st.queue_ok == 0, "T09 queue_ok");
    lab_require(st.waiters == 0, "T09 no waiter");

    sys_lab_checkpoint(0x543039, 1);
    sys_exit(0);
}
