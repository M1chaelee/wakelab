// src/kernel/lab/channel.c
/* WakeLab: 容量为 1 的实验缓冲区与生产/消费协议
 *
 * W1（默认）：消费者登记到等待队列，生产者在条件锁内 wake_all。
 * B1（-DLAB_B1_WAKEUP=1）：同一接口改用 B1 的 proc_sleep/proc_wakeup
 *   全进程表扫描路径，用于与 W1 做语义相同的性能对照。
 * M1（-DLAB_M1_VARIANT=1/2）：单一可解释错误，仅用于教学与测试。
 */
#include "mod.h"
#include "lab/method.h"
#include "proc/method.h"
#include "proc/type.h"
#include "lock/method.h"
#include "lib/method.h"
#include "trap/method.h"

static lab_channel_t channels[LAB_CHANNEL_COUNT];

/* 单核统计：写入发生在锁内或进程上下文，读取时短暂关中断 */
static uint64 stat_wakes;
static uint64 stat_notify_time;
static uint64 stat_read_cost;
static uint64 stat_clock_errors;
static uint64 stat_wake_ready;
static uint64 stat_waiter_visits;
static uint64 stat_slot_scans;

lab_channel_t *lab_channel_get(uint32 ch)
{
    if (ch >= LAB_CHANNEL_COUNT)
        return NULL;
    return &channels[ch];
}

void lab_init(void)
{
    trace_init();
    printf("LAB_SIZE proc=%u extension=%u queue=%u channel=%u record=%u\n",
           (uint32)sizeof(proc_t),
           (uint32)(__builtin_offsetof(proc_t, pgtbl) - __builtin_offsetof(proc_t, waitq)),
           (uint32)sizeof(waitq_t), (uint32)sizeof(lab_channel_t),
           (uint32)sizeof(lab_trace_record_t));
    for (uint32 i = 0; i < LAB_CHANNEL_COUNT; i++) {
        lab_channel_t *c = &channels[i];
        spinlock_init(&c->cond_lock, "labcond");
        c->q = waitq_get(i);
        c->value = 0;
        c->produced = 0;
        c->consumed = 0;
        c->count = 0;
        c->id = i;
    }
    stat_wakes = 0;
    stat_notify_time = stat_clock_errors = 0;
    uint64 start = lab_time(), prev = start;
    for (int i = 0; i < 1024; i++) {
        uint64 now = lab_time();
        if (now < prev)
            stat_clock_errors++;
        prev = now;
    }
    stat_read_cost = prev - start;
    if (!stat_read_cost)
        stat_clock_errors++;
    stat_wake_ready = 0;
    stat_waiter_visits = 0;
    stat_slot_scans = 0;
}

void lab_stat_waiter_visited(uint32 n)
{
    stat_waiter_visits += n;
}

void lab_stat_slot_scanned(uint32 n)
{
    stat_slot_scans += n;
}

void lab_stat_wake_ready(uint32 n)
{
    stat_wake_ready += n;
}

/* 唤醒：两种版本保持相同的 wake_all 语义 */
static void lab_wake(lab_channel_t *c)
{
    uint64 start = lab_time();
    stat_wakes++;
#if LAB_B1_WAKEUP
    /* B1 对照：扫描全部进程槽，代价与容量成正比 */
    trace_here(LAB_EV_WAKE_ATTEMPT, (uint16)c->id, 0, 0);
    lab_stat_slot_scanned(N_PROC);
    lab_stat_wake_ready((uint32)proc_wakeup_on(c, c->id));
#else
    waitq_wake_all(c->q);
#endif
    uint64 end = lab_time();
    if (end < start)
        stat_clock_errors++;
    else
        stat_notify_time += end - start;
}

/* 睡眠：调用者已持有条件锁，返回后仍持有条件锁。
 * 返回 -1 表示当前进程已在某队列中（明确拒绝），调用者不得忙等。
 * M1 变体不走这条路径，用 inline 避免 -Wunused-function。 */
static inline int lab_sleep(lab_channel_t *c)
{
#if LAB_B1_WAKEUP
    proc_sleep_on(c, &c->cond_lock, c->id);
    return 0;
#else
    return waitq_sleep(c->q, &c->cond_lock);
#endif
}

#if LAB_LESSON == 2
static inline uint32 lesson_count(lab_channel_t *c)
{
    assert(spinlock_holding(&c->cond_lock), "lesson_count: condition lock");
    trace_here(LAB_EV_CONDITION_CHECK, c->id, c->count, c->produced);
    return c->count;
}
#include "lessons/2/resume.h"
#endif

int lab_produce(uint32 ch, uint64 value)
{
    lab_channel_t *c = lab_channel_get(ch);
    if (c == NULL)
        return -1;

    spinlock_acquire(&c->cond_lock);

    if (c->count >= 1) {
        /* 满：不覆盖未消费数据，由调用者在安全点重试 */
        spinlock_release(&c->cond_lock);
        return -1;
    }

    c->value = value;
    c->count = 1;
    c->produced++;
    trace_here(LAB_EV_PRODUCE, (uint16)ch, value, c->produced);

    lab_wake(c);

    spinlock_release(&c->cond_lock);
    return 0;
}

int lab_consume(uint32 ch, uint64 *value)
{
    lab_channel_t *c = lab_channel_get(ch);
    if (c == NULL || value == NULL)
        return -1;

    spinlock_acquire(&c->cond_lock);

#if LAB_LESSON == 2
    if (lesson_count(c) == 0) {
        if (ch == 2) {
            /* 通道 0/1 握手，确保真实生产者在窗口内写入通道 2。 */
            uint64 ack;
            spinlock_release(&c->cond_lock);
            if (lab_produce(0, 1) != 0 || lab_consume(1, &ack) != 0 || ack != 2)
                return -1;
            spinlock_acquire(&c->cond_lock);
        }
        int sleeps = lesson_resume(c);
        assert(spinlock_holding(&c->cond_lock), "lesson_resume: condition lock");
        if (sleeps < 0 || !c->count) {
            spinlock_release(&c->cond_lock);
            printf("LAB_FAIL L2 resume failed on channel %d\n", (int)ch);
            return -1;
        }
        trace_here(LAB_EV_CHECKPOINT, ch, 0xE202, sleeps);
    }
#elif LAB_M1_VARIANT == 1
    /* 教学错误变体 1：依据释放条件锁之前的过期判断入睡。
     * 在 release 与 re-acquire 之间设置合法控制点，生产者可写入并通知；
     * 消费者随后仍按旧判断登记睡眠，形成丢失唤醒。 */
    trace_here(LAB_EV_CONDITION_CHECK, (uint16)ch, (uint64)c->count, c->produced);
    if (c->count == 0) {
        spinlock_release(&c->cond_lock);
        timer_wait(2);                 /* 控制点：不持有任何业务锁 */
        spinlock_acquire(&c->cond_lock);
        waitq_sleep(c->q, &c->cond_lock);
    }
#elif LAB_M1_VARIANT == 2
    /* 教学错误变体 2：一次性检查（if）而不是循环检查（while）。 */
    trace_here(LAB_EV_CONDITION_CHECK, (uint16)ch, (uint64)c->count, c->produced);
    if (c->count == 0)
        waitq_sleep(c->q, &c->cond_lock);
#else
    for (;;) {
        trace_here(LAB_EV_CONDITION_CHECK, (uint16)ch,
                   (uint64)c->count, c->produced);
        if (c->count > 0)
            break;
        if (lab_sleep(c) != 0) {       /* 返回后重新检查条件（while 语义） */
            /* 重复登记被拒：释放条件锁并返回错误，不在持锁状态忙等 */
            spinlock_release(&c->cond_lock);
            trace_here(LAB_EV_ASSERT_FAIL, (uint16)ch, 2, 0);
            return -1;
        }
    }
#endif

    *value = c->value;
    c->count = 0;
    c->consumed++;
    trace_here(LAB_EV_CONSUME, (uint16)ch, *value, c->consumed);

    spinlock_release(&c->cond_lock);
    return 0;
}

int lab_status(uint32 ch, lab_status_t *out)
{
    lab_channel_t *c = lab_channel_get(ch);
    if (c == NULL || out == NULL)
        return -1;

    spinlock_acquire(&c->cond_lock);

    out->count = c->count;
    out->produced = c->produced;
    out->consumed = c->consumed;
    out->waiters = LAB_B1_WAKEUP ? proc_sleepers(c) : waitq_waiter_count(c->q);
    out->slot = proc_slot();
    out->wakes = stat_wakes;
    out->wake_ready = stat_wake_ready;
    out->waiter_visits = stat_waiter_visits;
    out->slot_scans = stat_slot_scans;
    /* 0=W1，10=B1 扫描对照，1/2=M1 教学变体 */
    out->variant = LAB_VARIANT;
    out->queue_ok = (uint64)(waitq_check(c->q) == 0 ? 0 : 1);
    out->trace_count = trace_count();
    out->trace_dropped = trace_dropped();
    out->notify_time = stat_notify_time;
    out->clock_errors = stat_clock_errors;
    out->read_cost = stat_read_cost;
    out->now = lab_time();

    spinlock_release(&c->cond_lock);
    return 0;
}

int lab_check_queue(uint32 ch)
{
    lab_channel_t *c = lab_channel_get(ch);
    if (c == NULL)
        return -1;
    return waitq_check(c->q);
}
