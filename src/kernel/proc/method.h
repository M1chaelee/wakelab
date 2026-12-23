/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 基于本队 Lab 9（dbdd8bc）。WakeLab 修改：声明带通道编号的睡眠、唤醒和队列接口。 */
#pragma once

// proc.c: 进程管理相关

void proc_init();                                   // 进程模块初始化
proc_t *proc_alloc();                               // 进程申请
void proc_free(proc_t *p);                          // 进程释放

pgtbl_t proc_pgtbl_init(uint64 trapframe);          // 页表初始化
void proc_make_first();                             // 创建第一个用户进程
int proc_fork();                                    // 复制子进程
int proc_exec(char *path, char **argv);             // 执行ELF文件
int proc_wait(uint64 addr);                         // 等待子进程退出
void proc_exit(int exit_state);                     // 进程退出
void proc_yield();                                  // 进程放弃CPU
void proc_sleep(void *sleep_space, spinlock_t *lk); // 进程睡眠
void proc_wakeup(void *sleep_space);                // 进程唤醒
void proc_sched();                                  // 进程切换到调度器
void proc_scheduler();                              // 调度器选择合适的进程执行

void proc_sleep_on(void *space, spinlock_t *lock, int channel);
int proc_wakeup_on(void *space, int channel);
uint32 proc_sleepers(void *space);
uint32 proc_slot(void);
// waitq.c: WakeLab W1 等待队列

void waitq_init_all(void);                          // 初始化静态队列与子系统锁
waitq_t *waitq_get(uint32 id);                      // 按编号取队列，越界返回 NULL
int waitq_sleep(waitq_t *q, spinlock_t *cond_lock); // 登记并睡眠；返回时重新持有条件锁
void waitq_wake_all(waitq_t *q);                    // 全部唤醒并从队列摘除
uint32 waitq_waiter_count(waitq_t *q);              // 当前等待者数量
int waitq_check(waitq_t *q);                        // 结构检查：0 通过，-1 异常
int waitq_selftest(void);                           // 启动期自检：0 通过
