/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 基于本队 Lab 9（dbdd8bc）。WakeLab 修改：跟踪进程代次与调度，隔离两条唤醒路径并检查回收状态。 */
#include "../lab/method.h"
#include "mod.h"

// 这个文件通过make build生成, 是proczero对应的ELF文件
#include "../../user/initcode.h"
#define initcode target_user_initcode
#define initcode_len target_user_initcode_len

// in trampoline.S
extern char trampoline[];

// in swtch.S
extern void swtch(context_t *old, context_t *new);

// in trap/trap_user.c
extern void trap_user_return();

// 调度相关的调试输出(写报告截图时临时打开)
#define SCHED_DEBUG 0
// 睡眠/唤醒相关的调试输出
#define SLEEP_DEBUG 0

/* ------------本地变量----------- */

// 进程结构体数组 + 第一个用户进程的指针
static proc_t proc_list[N_PROC];
static proc_t *proczero;

// 全局pid + 保护它的锁
static int global_pid;
static spinlock_t pid_lk;

/*
    保护父子关系的全局锁。
    wait 扫描子进程、exit 发布僵尸状态并唤醒父进程都要持有它。
    锁序: wait_lk -> 进程的lk, 这样父锁/子锁不会形成环。
*/
static spinlock_t wait_lk;

/* 获取一个pid */
static int alloc_pid()
{
    int tmp = 0;
    spinlock_acquire(&pid_lk);
    assert(global_pid > 0, "alloc_pid: overflow");
    tmp = global_pid++;
    spinlock_release(&pid_lk);
    return tmp;
}

/* 给进程起个名字(仅用于debug) */
static void proc_set_name(proc_t *p, const char *name)
{
    int i = 0;
    while (name[i] != '\0' && i < (int)sizeof(p->name) - 1)
    {
        p->name[i] = name[i];
        i++;
    }
    p->name[i] = '\0';
}

/*
    新进程的内核执行流入口(由swtch跳转而来)
    此时调度器持有进程锁, 先交还锁, 再返回用户态
*/
static void proc_return()
{
    proc_t *p = myproc();
    assert(p != NULL, "proc_return: no current proc");

    // 调度器在切入前持有p->lk, 交还给它
    spinlock_release(&p->lk);

    // 磁盘读入会睡眠, 必须脱离进程锁之后再初始化文件系统
    // 只有proczero(pid == 1)负责一次性的全局初始化
    if (p->pid == 1) {
        fs_init();

        /* proczero 的工作目录和标准输入输出 */
        p->cwd = inode_get(ROOT_INODE);
        p->open_file[0] = file_open("/dev/stdin", FILE_OPEN_READ);
        p->open_file[1] = file_open("/dev/stdout", FILE_OPEN_WRITE);
        p->open_file[2] = file_open("/dev/stderr", FILE_OPEN_WRITE);
        assert(p->cwd != NULL && p->open_file[0] != NULL &&
               p->open_file[1] != NULL && p->open_file[2] != NULL,
               "proc_return: stdio init failed");
    }

    // 之后和lab4一样, 通过跳板回到用户态
    trap_user_return();
}

/* 进程模块初始化 */
void proc_init()
{
    spinlock_init(&pid_lk, "pid");
    spinlock_init(&wait_lk, "wait");

    // pid从1开始, 0留给"没有进程"
    global_pid = 1;

    for (int i = 0; i < N_PROC; i++)
    {
        proc_t *p = &proc_list[i];
        spinlock_init(&p->lk, "proc");

        p->pid = 0;
        p->name[0] = '\0';
        p->state = UNUSED;
        p->parent = NULL;
        p->exit_code = 0;
        p->sleep_space = NULL;

        p->pgtbl = NULL;
        p->heap_top = 0;
        p->heap_bottom = 0;
        p->ustack_npage = 0;
        p->mmap = NULL;
        p->mmap_hint = MMAP_BEGIN;
        p->tf = NULL;
        p->cwd = NULL;
        for (int j = 0; j < N_OPEN_FILE_PER_PROC; j++)
            p->open_file[j] = NULL;

        // 每个槽位预先分配了独立的内核栈, kvm_init中建立映射
        p->kstack = KSTACK(i);
        memset(&p->ctx, 0, sizeof(context_t));
    }
}

/*
    申请一个UNUSED进程结构体(返回时带锁)
    并执行通用的初始化逻辑
*/
proc_t *proc_alloc()
{
    for (int i = 0; i < N_PROC; i++)
    {
        proc_t *p = &proc_list[i];

        // 先上锁再检查状态, 否则两个CPU可能同时抢到同一个空槽
        spinlock_acquire(&p->lk);

        if (p->state != UNUSED)
        {
            spinlock_release(&p->lk);
            continue;
        }

        p->pid = alloc_pid();
        ++p->generation;
        p->waitq = NULL;
        p->wait_next = p->wait_prev = NULL;
        p->name[0] = '\0';
        p->parent = NULL;
        p->exit_code = 0;
        p->sleep_space = NULL;

        p->pgtbl = NULL;
        p->heap_top = 0;
        p->heap_bottom = 0;
        p->ustack_npage = 0;
        p->mmap = NULL;
        p->mmap_hint = MMAP_BEGIN;
        p->tf = NULL;
        p->cwd = NULL;
        for (int j = 0; j < N_OPEN_FILE_PER_PROC; j++)
            p->open_file[j] = NULL;

        p->kstack = KSTACK(i);
        memset(&p->ctx, 0, sizeof(context_t));
        // 第一次被调度时, 从proc_return开始执行
        p->ctx.ra = (uint64)proc_return;
        p->ctx.sp = KSTACK(i);

        p->state = RUNNABLE;

        // 带着锁返回, 由调用者完成剩余初始化后再解锁
        return p;
    }

    return NULL;
}

/*
    回收一个进程结构体并释放它包含的资源
    tips: 调用者需要持有进程锁, 函数返回后锁仍然由调用者释放
*/
void proc_free(proc_t *p)
{
    assert(!p->waitq && !p->wait_prev && !p->wait_next, "queued process freed");
    // 关闭打开的文件, 释放工作目录引用
    for (int i = 0; i < N_OPEN_FILE_PER_PROC; i++) {
        if (p->open_file[i] != NULL) {
            file_close(p->open_file[i]);
            p->open_file[i] = NULL;
        }
    }
    if (p->cwd != NULL) {
        inode_put(p->cwd);
        p->cwd = NULL;
    }

    // 用户页表、trapframe以及所有用户物理页
    if (p->pgtbl != NULL)
        uvm_destroy_pgtbl(p->pgtbl);

    // 归还mmap区域的链表节点
    while (p->mmap != NULL)
    {
        mmap_region_t *next = p->mmap->next;
        mmap_region_free(p->mmap);
        p->mmap = next;
    }

    // 内核栈来自kvm_init预留的固定N_PROC页, 不需要在这里释放

    p->pid = 0;
    p->name[0] = '\0';
    p->state = UNUSED;
    p->parent = NULL;
    p->exit_code = 0;
    p->sleep_space = NULL;

    p->pgtbl = NULL;
    p->tf = NULL;
    p->heap_top = 0;
    p->heap_bottom = 0;
    p->ustack_npage = 0;
    p->mmap_hint = MMAP_BEGIN;
}

/*
    获得一个初始化过的用户页表
    完成trapframe和trampoline的映射
*/
pgtbl_t proc_pgtbl_init(uint64 trapframe)
{
    // 顶级页表页本身也是一个4KB物理页, pmem_alloc返回时已经清零
    pgtbl_t pgtbl = (pgtbl_t)pmem_alloc(true);

    // 跳板页: 和内核页表映射到同一个虚拟地址 TRAMPOLINE
    // 这样切换页表的那一瞬间, 正在执行的跳板代码不会"脚下踩空"
    // 跳板只给S-mode执行, 不加PTE_U
    vm_mappages(pgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

    // trapframe: 保存用户寄存器现场, 同样只给S-mode读写, 不加PTE_U
    vm_mappages(pgtbl, TRAPFRAME, trapframe, PGSIZE, PTE_R | PTE_W);

    return pgtbl;
}

/*
    第一个用户态进程的创建
    它的代码和数据位于initcode.h的initcode数组

    第一个进程的用户地址空间布局:
    trapoline   (1 page)
    trapframe   (1 page)
    ustack      (1 page)
    .......
                        <--heap_top
    code + data (1 page)
    empty space (1 page) 最低的4096字节 不分配物理页，同时不可访问
*/
void proc_make_first()
{
    // 和fork出来的进程走同一套PCB分配流程
    proczero = proc_alloc();
    assert(proczero != NULL, "proc_make_first: no free proc");
    proc_set_name(proczero, "proczero");

    // 1. trapframe: 进程的用户态/内核态切换现场, 由内核持有
    uint64 tf_pa = (uint64)pmem_alloc(true);
    proczero->tf = (trapframe_t *)tf_pa;

    // 2. 用户页表(已含trampoline和trapframe的映射)
    proczero->pgtbl = proc_pgtbl_init(tf_pa);

    // 3. 用户栈: 紧贴trapframe下方, 向低地址增长
    proczero->ustack_npage = 1;
    uint64 ustack_bottom = TRAPFRAME - proczero->ustack_npage * PGSIZE;
    uint64 ustack_pa = (uint64)pmem_alloc(false);
    vm_mappages(proczero->pgtbl, ustack_bottom, ustack_pa, PGSIZE, PTE_R | PTE_W | PTE_U);

    // 4. 堆紧接在 code+data 之后, 向高地址增长
    proczero->heap_top = USER_BASE + PGSIZE;
    proczero->heap_bottom = USER_BASE + PGSIZE;
    proczero->mmap = NULL;
    proczero->mmap_hint = MMAP_BEGIN;

    // 5. 用户程序镜像(code + data): 去掉ELF头的裸二进制, 直接拷进一个物理页
    assert(initcode_len <= PGSIZE, "proc_make_first: initcode larger than one page");
    uint64 code_pa = (uint64)pmem_alloc(false);
    memmove((void *)code_pa, initcode, initcode_len);
    vm_mappages(proczero->pgtbl, USER_BASE, code_pa, PGSIZE, PTE_R | PTE_W | PTE_X | PTE_U);

    // 6. trapframe的初始内容: 用户程序入口 + 用户栈顶
    proczero->tf->user_to_kern_epc = USER_BASE;
    proczero->tf->sp = TRAPFRAME;

    // 7. ctx.ra/ctx.sp已在proc_alloc中设为proc_return和内核栈顶
    // 这里只完成初始化并解锁, 由main进入调度器后自然地被选中执行
    spinlock_release(&proczero->lk);
}

/*
    父进程产生子进程
    UNUSED -> RUNNABLE
*/
int proc_fork()
{
    proc_t *parent = myproc();
    proc_t *p = proc_alloc();

    if (p == NULL)
        return -1;

    proc_set_name(p, "child");

    // p->parent只在父进程自己fork时写入, 此时不存在并发写者
    p->parent = parent;

    // 1. 复制用户寄存器现场; 子进程的返回值是0
    uint64 tf_pa = (uint64)pmem_alloc(true);
    p->tf = (trapframe_t *)tf_pa;
    memmove(p->tf, parent->tf, sizeof(trapframe_t));
    p->tf->a0 = 0;

    // 2. 子进程拥有独立的页表(trampoline + 自己的trapframe)
    p->pgtbl = proc_pgtbl_init(tf_pa);

    // 3. 复制用户空间的堆/栈/mmap元信息
    p->heap_top = parent->heap_top;
    p->heap_bottom = parent->heap_bottom;
    p->ustack_npage = parent->ustack_npage;
    p->mmap_hint = parent->mmap_hint;

    // 4. 独立复制父进程的用户物理页(代码区 + 堆 + 栈 + mmap区)
    uvm_copy_pgtbl(parent->pgtbl, p->pgtbl, parent->heap_top,
                   parent->ustack_npage, parent->mmap);

    // 5. mmap链表也要复制一份, 不能和父进程共享节点
    mmap_region_t **tail = &p->mmap;
    for (mmap_region_t *cur = parent->mmap; cur != NULL; cur = cur->next)
    {
        mmap_region_t *node = mmap_region_alloc();
        if (node == NULL)
        {
            proc_free(p);
            spinlock_release(&p->lk);
            return -1;
        }
        node->begin = cur->begin;
        node->npages = cur->npages;
        node->next = NULL;

        *tail = node;
        tail = &node->next;
    }

    // 6. 继承父进程的打开文件和工作目录
    for (int i = 0; i < N_OPEN_FILE_PER_PROC; i++)
        p->open_file[i] = parent->open_file[i] == NULL
                              ? NULL : file_dup(parent->open_file[i]);
    p->cwd = parent->cwd == NULL ? NULL : inode_dup(parent->cwd);

    // 7. 子进程的ctx由proc_alloc设置好了(proc_return + 独立内核栈)
    p->state = RUNNABLE;
    int pid = p->pid;

    spinlock_release(&p->lk);

    return pid;
}

/*
    进程主动放弃CPU控制权
    RUNNING->RUNNABLE
*/
void proc_yield()
{
    proc_t *p = myproc();

    // 调度器/启动阶段没有当前进程, 不能对空进程操作
    if (p == NULL)
        return;

    spinlock_acquire(&p->lk);
    // 只有真正在CPU上运行的进程才需要让出
    if (p->state == RUNNING)
    {
        p->state = RUNNABLE;
        proc_sched();
    }
    spinlock_release(&p->lk);
}

/*
    当父进程退出时, 让它的所有子进程认proczero为父
    因为proczero永不退出, 可以回收子进程的资源
    tips: 调用者持有wait_lk和parent->lk
*/
static void proc_reparent(proc_t *parent)
{
    for (int i = 0; i < N_PROC; i++)
    {
        proc_t *c = &proc_list[i];
        if (c == parent)
            continue;

        if (c->parent == parent)
            c->parent = proczero;
    }
}

/*
    唤醒等待呼叫的进程
    由proc_exit调用
    tips: 调用者需要持有p的进程锁
*/
static void proc_try_wakeup(proc_t *p)
{
    // proc_wait睡眠时以自己为等待对象
    if (p->state == SLEEPING && p->sleep_space == p)
    {
#if SLEEP_DEBUG
        printf("proc %d is wakeup!\n", p->pid);
#endif
        p->state = RUNNABLE;
    }
}

/*
    进程退出
    RUNNING -> ZOMBIE
*/
void proc_exit(int exit_code)
{
    proc_t *p = myproc();
    assert(p != NULL, "proc_exit: no current proc");

    // 先拿全局父子关系锁, 再拿自己的锁: 与wait的锁序一致
    spinlock_acquire(&wait_lk);
    spinlock_acquire(&p->lk);

    p->exit_code = exit_code;
    assert(!p->waitq, "queued process exiting");
    p->state = ZOMBIE;
    trace_here(LAB_EV_EXIT, 0, p->exit_code, 0);

    // 自己的子进程全部过继给proczero
    proc_reparent(p);

    // 唤醒正在wait自己的父进程(父进程可能正在睡眠)
    if (p->parent != NULL)
    {
        spinlock_acquire(&p->parent->lk);
        proc_try_wakeup(p->parent);
        spinlock_release(&p->parent->lk);
    }

    spinlock_release(&wait_lk);

    // 带着自己的锁切回调度器, 由调度器在下次切入其他进程时释放
    // ZOMBIE进程不会再被选中, 因此不会返回
    proc_sched();

    panic("proc_exit: zombie return");
}

/*
    父进程等待一个子进程进入ZOMBIE状态
    1. 如果等到: 释放子进程, 返回子进程的pid, 将子进程的退出状态传出到user_addr
    2. 如果发现没孩子: 返回-1
    3. 如果没等到: 父进程进入睡眠状态
*/
int proc_wait(uint64 user_addr)
{
    proc_t *p = myproc();

    for (;;)
    {
        int havekids = 0;

        // 扫描子进程的整个过程都持有wait_lk
        spinlock_acquire(&wait_lk);

        for (int i = 0; i < N_PROC; i++)
        {
            proc_t *c = &proc_list[i];

            // c->parent由wait_lk保护
            if (c->parent != p)
                continue;

            havekids = 1;

            spinlock_acquire(&c->lk);
            if (c->state == ZOMBIE)
            {
                int pid = c->pid;
                int code = c->exit_code;

                // user_addr == 0 表示父进程不关心退出状态
                if (user_addr != 0)
                    uvm_copyout(p->pgtbl, user_addr, (uint64)&code, sizeof(int));

                // 回收子进程(需要持有c->lk), 之后释放锁
                proc_free(c);
                spinlock_release(&c->lk);

                spinlock_release(&wait_lk);
                return pid;
            }
            spinlock_release(&c->lk);
        }

        if (!havekids)
        {
            spinlock_release(&wait_lk);
            return -1;
        }

        // 有孩子但还没退出: 以自己为等待对象睡眠
        // proc_sleep会在入睡前释放wait_lk, 醒来后重新持有
        proc_sleep(p, &wait_lk);

        // 醒来时wait_lk已经重新拿到, 下一轮循环还要再acquire, 先释放
        spinlock_release(&wait_lk);
    }
}

/*
    进程等待sleep_space对应的资源, 进入睡眠状态
    RUNNING -> SLEEPING
*/
void proc_sleep(void *sleep_space, spinlock_t *lock)
{
    proc_sleep_on(sleep_space, lock, -1);
}

void proc_sleep_on(void *sleep_space, spinlock_t *lock, int channel)
{
    proc_t *p = myproc();
    assert(p != NULL, "proc_sleep: no current proc");

    // 1. 先拿自己的锁: 从这一刻起"检查条件->入睡"不会被打断
    spinlock_acquire(&p->lk);

    p->sleep_space = sleep_space;
    p->state = SLEEPING;
    if (channel >= 0)
        trace_here(LAB_EV_SLEEP, channel, p->generation, 0);

#if SLEEP_DEBUG
    printf("proc %d is sleeping!\n", p->pid);
#endif

    // 2. 条件已经记录在案, 可以释放条件锁了
    //    这样唤醒者拿到锁后能看到SLEEPING并把自己改为RUNNABLE
    spinlock_release(lock);

    // 3. 切回调度器; 再次被调度时从这句之后继续, 且p->lk由调度器重新持有
    proc_sched();

    // 4. 醒来后清理等待状态并交还进程锁
    p->sleep_space = NULL;
    spinlock_release(&p->lk);

    // 5. 恢复条件锁, 调用者继续在临界区里检查条件
    spinlock_acquire(lock);
}

/*
    唤醒所有等待sleep_space的进程
    SLEEPING -> RUNNABLE
*/
void proc_wakeup(void *sleep_space)
{
    proc_wakeup_on(sleep_space, -1);
}

uint32 proc_slot(void)
{
    return myproc() - proc_list;
}

uint32 proc_sleepers(void *space)
{
    uint32 n = 0;
    for (proc_t *p = proc_list; p != proc_list + N_PROC; ++p) {
        if (p == myproc())
            continue;
        spinlock_acquire(&p->lk);
        n += p->state == SLEEPING && !p->waitq && p->sleep_space == space;
        spinlock_release(&p->lk);
    }
    return n;
}

int proc_wakeup_on(void *sleep_space, int channel)
{
    int count = 0;
    for (int i = 0; i < N_PROC; i++)
    {
        proc_t *p = &proc_list[i];

        if (p == myproc())
            continue;
        spinlock_acquire(&p->lk);
        if (!p->waitq && p->state == SLEEPING && p->sleep_space == sleep_space)
        {
#if SLEEP_DEBUG
            printf("proc %d is wakeup!\n", p->pid);
#endif
            p->state = RUNNABLE;
            ++count;
            if (channel >= 0)
                trace_record(LAB_EV_WAKE_READY, channel, p->pid, p->generation, p->state, 0, 0);
        }
        spinlock_release(&p->lk);
    }
    return count;
}

/*
    用户进程切换到调度器
    tips: 调用者保证持有当前进程的锁
*/
void proc_sched()
{
    proc_t *p = myproc();
    assert(p != NULL, "proc_sched: no current proc");
    // 切出时只能持有当前进程锁, 不能携带其他自旋锁
    assert(spinlock_holding(&p->lk), "proc_sched: p->lk not held");

    // 保存当前进程的内核上下文, 回到调度器
    // 下次被调度时从这里返回, 此时p->lk由调度器重新持有
    cpu_t *cpu = mycpu();
    assert(cpu->noff == 1 && !intr_get() && p->state != RUNNING, "proc_sched: lock depth/state");
    int saved = cpu->origin;
    swtch(&p->ctx, &cpu->ctx);
    mycpu()->origin = saved;
}

/*
    调度器
    RUNNABLE->RUNNING
*/
void proc_scheduler()
{
    for (;;)
    {
        // 调度器本身不是进程, 可以开中断响应时钟/串口
        intr_on();

        int found = 0;

        for (int i = 0; i < N_PROC; i++)
        {
            proc_t *p = &proc_list[i];

            spinlock_acquire(&p->lk);

            // 只调度RUNNABLE的进程: ZOMBIE/SLEEPING都不能被选中
            if (p->state == RUNNABLE)
            {
                found = 1;
                p->state = RUNNING;
                mycpu()->proc = p;
                trace_record(LAB_EV_DISPATCH, 0, p->pid, p->generation, p->state, 0, 0);

#if SCHED_DEBUG
                printf("proc %d is running...\n", p->pid);
#endif

                // 切入用户进程; 返回时说明该进程已经切回调度器
                swtch(&mycpu()->ctx, &p->ctx);

                // 调度器执行期间没有当前进程
                mycpu()->proc = NULL;
            }

            // 交接: 切出者持有的锁由调度器在这里释放
            spinlock_release(&p->lk);
        }

        if (!found)
            asm volatile("wfi");
    }
}
