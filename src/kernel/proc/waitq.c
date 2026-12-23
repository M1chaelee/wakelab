// src/kernel/proc/waitq.c
/* WakeLab W1: 按资源的等待队列
 *
 * 锁顺序约定（见 docs/DESIGN.md）：
 *     条件锁 -> 等待子系统锁(wait_lock) -> 目标进程锁(p->lk)
 * 进入 proc_sched 时只允许持有当前进程锁，且中断关闭。
 */
#include "mod.h"
#include "proc/method.h"
#include "proc/type.h"
#include "lock/method.h"
#include "lib/method.h"
#include "lab/method.h"

#define WAITQ_COUNT LAB_CHANNEL_COUNT

static waitq_t waitqs[WAITQ_COUNT];
static spinlock_t wait_lock;

/* 以下三个函数要求调用者已持有 wait_lock */
static void enqueue_locked(waitq_t *q, proc_t *p)
{
    p->wait_prev = q->tail;
    p->wait_next = NULL;
    if (q->tail != NULL)
        q->tail->wait_next = p;
    else
        q->head = p;
    q->tail = p;
    q->count++;
    p->waitq = q;
}

static void dequeue_locked(waitq_t *q, proc_t *p)
{
    if (p->wait_prev != NULL)
        p->wait_prev->wait_next = p->wait_next;
    else
        q->head = p->wait_next;
    if (p->wait_next != NULL)
        p->wait_next->wait_prev = p->wait_prev;
    else
        q->tail = p->wait_prev;
    if (q->count > 0)
        q->count--;
    p->waitq = NULL;
    p->wait_prev = NULL;
    p->wait_next = NULL;
}

/* 一个进程最多登记在一个队列（I01）；重复登记明确拒绝，T09 验证该分支。 */
static int enqueue_checked_locked(waitq_t *q, proc_t *p)
{
    if (p->waitq != NULL)
        return -1;
    enqueue_locked(q, p);
    return 0;
}

void waitq_init_all(void)
{
    spinlock_init(&wait_lock, "waitq");
    for (uint32 i = 0; i < WAITQ_COUNT; i++) {
        waitqs[i].id = i;
        waitqs[i].head = NULL;
        waitqs[i].tail = NULL;
        waitqs[i].count = 0;
    }
}

waitq_t *waitq_get(uint32 id)
{
    if (id >= WAITQ_COUNT)
        return NULL;
    return &waitqs[id];
}

/*
    进程登记到队列并睡眠。
    调用前提：调用者持有 cond_lock，并已在循环中检查过条件（返回后必须重新检查）。
    睡眠期间释放 cond_lock；返回时重新持有它。
    返回 0 表示正常睡眠后被唤醒；-1 表示当前进程已在某队列中（明确拒绝，条件锁仍被持有）。
*/
int waitq_sleep(waitq_t *q, spinlock_t *cond_lock)
{
    proc_t *p = myproc();

    if (q == NULL || cond_lock == NULL)
        return -1;
    assert(p != NULL, "waitq_sleep: no running proc");
    assert(spinlock_holding(cond_lock), "waitq_sleep: condition lock required");

    spinlock_acquire(&wait_lock);
    if (p->waitq != NULL) {
        spinlock_release(&wait_lock);
        trace_here(LAB_EV_ASSERT_FAIL, (uint16)q->id, (uint64)p->waitq->id, 0);
        return -1;
    }

    spinlock_acquire(&p->lk);
    if (enqueue_checked_locked(q, p) != 0) {
        /* 理论上不可达：上面的检查与这里之间不会释放 wait_lock */
        spinlock_release(&p->lk);
        spinlock_release(&wait_lock);
        trace_here(LAB_EV_ASSERT_FAIL, (uint16)q->id, 1, 0);
        return -1;
    }

    p->state = SLEEPING;
    p->sleep_space = NULL;  /* W1 睡眠不参与 B1 的全表扫描唤醒 */

    trace_here(LAB_EV_WAIT_ENQUEUE, (uint16)q->id, (uint64)p->pid, (uint64)p->generation);
    trace_here(LAB_EV_SLEEP, (uint16)q->id, (uint64)p->generation, (uint64)q->count);

    /* 登记完成后再释放条件锁：生产者不可能看到"检查过但未登记"的空隙 */
    spinlock_release(cond_lock);
    spinlock_release(&wait_lock);

    proc_sched();  /* 返回时调度器已重新持有 p->lk */

    spinlock_release(&p->lk);
    spinlock_acquire(cond_lock);
    return 0;
}

/*
    唤醒队列中的全部等待者（wake_all 语义）。
    调用前提：调用者持有对应条件锁，且资源条件已经更新。
*/
void waitq_wake_all(waitq_t *q)
{
    if (q == NULL)
        return;

    trace_here(LAB_EV_WAKE_ATTEMPT, (uint16)q->id, (uint64)q->count, 0);

    spinlock_acquire(&wait_lock);

    proc_t *p = q->head;
    while (p != NULL) {
        proc_t *next = p->wait_next;  /* 先保存后继，再摘链 */
        lab_stat_waiter_visited(1);   /* 访问节点即计数，不只看成功摘链 */

        spinlock_acquire(&p->lk);
        if (p->waitq == q && p->state == SLEEPING) {
            dequeue_locked(q, p);
            p->state = RUNNABLE;
            lab_stat_wake_ready(1);
            trace_record(LAB_EV_WAKE_READY, (uint16)q->id,
                         (uint32)p->pid, p->generation, (uint8)p->state,
                         (uint64)q->count, 0);
        }
        spinlock_release(&p->lk);

        p = next;
    }

    spinlock_release(&wait_lock);
}

uint32 waitq_waiter_count(waitq_t *q)
{
    if (q == NULL)
        return 0;
    spinlock_acquire(&wait_lock);
    uint32 n = q->count;
    spinlock_release(&wait_lock);
    return n;
}

/*
    结构检查（I02/I07）：队列节点数、双向链表、进程状态一致。
    首版单核下，队列成员的状态只会由持有 wait_lock 的 wake_all 改变，
    因此这里读取 p->state 不需要再获取 p->lk。
*/
#if LAB_LESSON == 3
#include "lessons/3/audit.h"
#endif
int waitq_check(waitq_t *q)
{
    if (q == NULL)
        return -1;

    int ok = 1;
    spinlock_acquire(&wait_lock);

    uint32 n = 0;
    proc_t *prev = NULL;
    for (proc_t *p = q->head; p != NULL; p = p->wait_next) {
        if (n >= N_PROC) {          /* 链表成环或超长 */
            ok = 0;
            break;
        }
        if (p->wait_prev != prev || p->waitq != q || p->state != SLEEPING)
            ok = 0;
        prev = p;
        n++;
    }
    if (q->tail != prev || q->count != n)
        ok = 0;
    if (q->head == NULL && q->count != 0)
        ok = 0;

#if LAB_LESSON == 3
    if (ok && lesson_audit(q) != 0)
        ok = 0;
#endif
    spinlock_release(&wait_lock);
    return ok ? 0 : -1;
}

#if LAB_LESSON == 3
/* 启动时尚无并发调度。变更和恢复均在锁内，调用检查前先解锁。 */
static void lesson_faults(waitq_t *q)
{
    static proc_t a, b, c;
    spinlock_acquire(&wait_lock);
    a.pid = c.pid = 41;
    b.pid = 42;
    a.generation = b.generation = 1;
    c.generation = 2;
    a.state = b.state = c.state = SLEEPING;
    enqueue_locked(q, &a);
    enqueue_locked(q, &b);
    enqueue_locked(q, &c);
    spinlock_release(&wait_lock);
    int healthy = waitq_check(q) == 0;

    spinlock_acquire(&wait_lock);
    b.sleep_space = q;
    spinlock_release(&wait_lock);
    int mixed = waitq_check(q) == -1;

    spinlock_acquire(&wait_lock);
    mixed = mixed && b.sleep_space == q;
    b.sleep_space = NULL;
    c.generation = a.generation;
    spinlock_release(&wait_lock);
    int duplicate = waitq_check(q) == -1;

    spinlock_acquire(&wait_lock);
    duplicate = duplicate && c.generation == a.generation;
    c.generation = 2;
    spinlock_release(&wait_lock);
    int restored = waitq_check(q) == 0;
    spinlock_acquire(&wait_lock);
    dequeue_locked(q, &b);
    dequeue_locked(q, &a);
    dequeue_locked(q, &c);
    spinlock_release(&wait_lock);
    restored = restored && waitq_check(q) == 0;
    printf("L3_AUDIT healthy=%d mixed=%d duplicate=%d restored=%d\n",
           healthy, mixed, duplicate, restored);
}
#endif

/* 启动期自检：基本装入/摘除/拒绝重复登记，不依赖调度器 */
int waitq_selftest(void)
{
    static proc_t dummy;
    int ok = 1;

    memset(&dummy, 0, sizeof(dummy));
    spinlock_init(&dummy.lk, "waitq_dummy");
    dummy.pid = 0;
    dummy.generation = 0;

    waitq_t *q = &waitqs[0];

    spinlock_acquire(&wait_lock);

    if (q->head != NULL || q->tail != NULL || q->count != 0)
        ok = 0;

    if (enqueue_checked_locked(q, &dummy) != 0)
        ok = 0;
    if (q->count != 1 || q->head != &dummy || q->tail != &dummy || dummy.waitq != q)
        ok = 0;

    if (enqueue_checked_locked(q, &dummy) == 0)  /* 第二次必须被拒绝 */
        ok = 0;
    if (q->count != 1)
        ok = 0;

    dequeue_locked(q, &dummy);
    if (q->count != 0 || q->head != NULL || q->tail != NULL ||
        dummy.waitq != NULL || dummy.wait_prev != NULL || dummy.wait_next != NULL)
        ok = 0;

    spinlock_release(&wait_lock);

    /* I07：waitq_check 必须能检出计数与实际节点不一致 */
    waitq_t *probe = &waitqs[WAITQ_COUNT - 1];
    spinlock_acquire(&wait_lock);
    if (enqueue_checked_locked(probe, &dummy) != 0)
        ok = 0;
    dummy.state = SLEEPING;
    spinlock_release(&wait_lock);

    if (waitq_check(probe) != 0)          /* 健康队列应通过 */
        ok = 0;

    spinlock_acquire(&wait_lock);
    probe->count++;                       /* 人为破坏计数 */
    spinlock_release(&wait_lock);
    if (waitq_check(probe) != -1)         /* 必须被检出 */
        ok = 0;

    spinlock_acquire(&wait_lock);
    probe->count--;
    dequeue_locked(probe, &dummy);
    dummy.state = UNUSED;
    spinlock_release(&wait_lock);

    if (waitq_check(probe) != 0)          /* 修复后恢复一致 */
        ok = 0;

#if LAB_LESSON == 3
    lesson_faults(probe);
#endif
    return ok ? 0 : -1;
}
