/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#include "../proc/method.h"

// 睡眠锁初始化
void sleeplock_init(sleeplock_t *lk, char *name)
{
    spinlock_init(&lk->lock, name);
    lk->locked = 0;
    lk->name = name;
    lk->pid = 0;
}

// 检查当前进程是否持有睡眠锁
bool sleeplock_holding(sleeplock_t *lk)
{
    proc_t *p = myproc();

    // 调度的原生进程没有proc, 不可能持有睡眠锁
    if (p == NULL)
        return false;

    return lk->locked && lk->pid == p->pid;
}

// 当前进程尝试获取睡眠锁, 失败进入睡眠状态
void sleeplock_acquire(sleeplock_t *lk)
{
    proc_t *p = myproc();
    assert(p != NULL, "sleeplock_acquire: no current proc");

    spinlock_acquire(&lk->lock);

    // 醒来后锁可能又被别人拿走了, 所以必须循环重查
    while (lk->locked)
    {
        // 以睡眠锁本身为等待对象, 同时把内部自旋锁交给proc_sleep
        // proc_sleep会在入睡前释放它, 醒来后重新持有
        proc_sleep(lk, &lk->lock);
    }

    lk->locked = 1;
    lk->pid = p->pid;

    spinlock_release(&lk->lock);
}

// 释放睡眠锁, 唤醒其他等待睡眠锁的进程
void sleeplock_release(sleeplock_t *lk)
{
    spinlock_acquire(&lk->lock);

    assert(lk->locked, "sleeplock_release: not locked");
    assert(sleeplock_holding(lk), "sleeplock_release: not the owner");

    lk->locked = 0;
    lk->pid = 0;

    spinlock_release(&lk->lock);

    // 在锁外唤醒, 避免proc_wakeup重新获取这把自旋锁
    proc_wakeup(lk);
}
