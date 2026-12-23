// src/kernel/lab/trace.c
/* WakeLab: 定长事件缓冲区
 *
 * 写入路径不分配内存、不打印、不获取任何业务锁，只用极短的本地中断保护。
 * 缓冲区写满后只增加 dropped 计数，不静默覆盖；冻结后不再写入。
 */
#include "mod.h"
#include "trap/type.h"

#include "lab/method.h"
#include "proc/type.h"
#include "lock/method.h"
#include "lib/method.h"

/* RV64，对齐的 CLINT mtime 已在 kvm.c 映射。禁止编译器跨读数搬移内存操作。 */
uint64 lab_time(void)
{
    asm volatile("fence iorw, iorw" ::: "memory");
    uint64 now = *(volatile uint64 *)CLINT_MTIME;
    asm volatile("fence iorw, iorw" ::: "memory");
    return now;
}
static lab_trace_record_t recs[LAB_TRACE_CAPACITY];
static uint32 rec_count;
static uint32 rec_dropped;
static uint64 rec_next_seq;
static int rec_enabled = 1;
static int rec_frozen = 0;

void trace_init(void)
{
    push_off();
    rec_count = 0;
    rec_dropped = 0;
    rec_next_seq = 0;
    rec_enabled = 1;
    rec_frozen = 0;
    pop_off();
}

void trace_record(uint16 event, uint16 qid, uint32 pid, uint32 gen,
                  uint8 state, uint64 a0, uint64 a1)
{
    if (!rec_enabled || (rec_enabled == 2 && event != LAB_EV_WAKE_READY && event != LAB_EV_DISPATCH))
        return;

    push_off();
    if (rec_frozen) {
        pop_off();
        return;
    }
    if (rec_count >= LAB_TRACE_CAPACITY) {
        rec_dropped++;
        pop_off();
        return;
    }

    lab_trace_record_t *r = &recs[rec_count];
    r->seq = rec_next_seq++;
    r->time = lab_time();
    r->pid = pid;
    r->generation = gen;
    r->queue_id = qid;
    r->event = event;
    r->state = state;
    r->cpu = (uint8)mycpuid();
    r->flags = LAB_TRACE_FLAG_TIME_VALID;                      /* bit0=1 表示 time 有效 */
    r->arg0 = a0;
    r->arg1 = a1;
    rec_count++;

    pop_off();
}

void trace_here(uint16 event, uint16 qid, uint64 a0, uint64 a1)
{
    proc_t *p = myproc();
    trace_record(event, qid,
                 p != NULL ? (uint32)p->pid : 0u,
                 p != NULL ? p->generation : 0u,
                 p != NULL ? (uint8)p->state : 0u,
                 a0, a1);
}

void trace_freeze(void)
{
    push_off();
    rec_frozen = 1;
    pop_off();
}

/* 导出：必须在普通进程上下文调用，且不持有业务锁 */
int trace_export(void)
{
    if (!rec_frozen)
        trace_freeze();

    printf("LAB_BEGIN schema_version=2 variant=%u count=%u dropped=%u\n",
           (uint32)(LAB_M1_VARIANT + (LAB_B1_WAKEUP ? 10 : 0)),
           rec_count, rec_dropped);

    for (uint32 i = 0; i < rec_count; i++) {
        lab_trace_record_t *r = &recs[i];
        printf("LAB_EVENT seq=%u pid=%u gen=%u q=%u ev=%u st=%u cpu=%u fl=%u a0=%p a1=%p time=%p\n",
               (uint32)r->seq, r->pid, r->generation,
               (uint32)r->queue_id, (uint32)r->event, (uint32)r->state,
               (uint32)r->cpu, (uint32)r->flags, r->arg0, r->arg1, r->time);
    }

    printf("LAB_END count=%u dropped=%u\n", rec_count, rec_dropped);
    return (int)rec_count;
}

int trace_set_enabled(int on)
{
    push_off();
    if (rec_frozen) {
        /* 冻结后的记录是导出依据。每次启动只允许一个窗口，
         * 重开、关闭或重置都返回错误，并保持原记录不变。 */
        pop_off();
        return -1;
    }
    int prev = rec_enabled;
    if (on == 2) {
        // 专用性能窗口，清除启动和预热事件。窗口仅记录就绪和调度。
        rec_count = rec_dropped = rec_next_seq = 0;
    }
    rec_enabled = on == 2 ? 2 : !!on;
    pop_off();
    return prev;
}

uint32 trace_count(void)
{
    push_off();
    uint32 n = rec_count;
    pop_off();
    return n;
}

uint32 trace_dropped(void)
{
    push_off();
    uint32 n = rec_dropped;
    pop_off();
    return n;
}
