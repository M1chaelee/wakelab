/*
 * T10：追踪缓冲区满时输出不完整状态。
 * 期望：dropped > 0，导出记录数与缓冲区计数一致；
 * 分析器应据此报告 INCOMPLETE，不得给出完整性结论。
 */
#include "lab.h"

void main(int argc, char **argv)
{
    lab_status_view_t st;

    /* 每轮至少 4 个事件，2500 轮远超 4096 条容量 */
    for (uint32 i = 0; i < 2500; i++) {
        lab_require(sys_lab_produce(0, (uint64)i) == 0, "T10 produce");
        lab_require(sys_lab_consume(0) == (int64)i, "T10 consume");
    }

    sys_lab_trace_freeze();
    int64 exported = sys_lab_trace_export();

    lab_require(lab_view_status(0, &st) == 0, "T10 status");
    lab_require(st.trace_dropped > 0, "T10 expected dropped events");
    lab_require((uint64)exported == st.trace_count, "T10 exported equals count");

    fprintf(STDOUT, "TRACE_OVERFLOW_DETECTED count=%d dropped=%d\n",
            (int)st.trace_count, (int)st.trace_dropped);
    sys_exit(0);
}
