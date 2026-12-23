/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 基于本队 Lab 9（dbdd8bc）。WakeLab 修改：实现通道操作、队列检查、事件导出和统计接口。 */
#include "mod.h"
#include "../proc/method.h"
#include "../trap/method.h"

// 睡眠计时调试输出(写报告截图时临时打开)
#define TIMER_DEBUG 0

/*
    用户堆空间伸缩
    uint64 new_heap_top (如果是0, 代表查询当前堆顶位置)
    成功返回new_heap_top, 失败返回-1
*/
uint64 sys_brk()
{
    proc_t *p = myproc();
    uint64 new_heap_top;

    arg_uint64(0, &new_heap_top);

    // 0 表示只查询当前堆顶
    if (new_heap_top == 0)
        return p->heap_top;

    // 堆顶请求没有变化
    if (new_heap_top == p->heap_top)
        return p->heap_top;

    // 不能低于用户镜像末尾, 也不能撞进mmap区域
    if (new_heap_top < p->heap_bottom || new_heap_top > MMAP_BEGIN)
        return (uint64)-1;

    uint64 diff = (new_heap_top > p->heap_top) ? (new_heap_top - p->heap_top)
                                               : (p->heap_top - new_heap_top);
    if (diff > 0xFFFFFFFFull)
        return (uint64)-1;

    if (new_heap_top > p->heap_top)
        p->heap_top = uvm_heap_grow(p->pgtbl, p->heap_top, (uint32)diff, PTE_R | PTE_W);
    else
        p->heap_top = uvm_heap_ungrow(p->pgtbl, p->heap_top, (uint32)diff);

    return p->heap_top;
}

/*
    增加一段内存映射
    uint64 start 起始地址
    uint32 len   范围 (字节,需检查是否是page-aligned)
    成功返回映射空间的起始地址, 失败返回-1
*/
uint64 sys_mmap()
{
    uint64 begin;
    uint32 len;

    arg_uint64(0, &begin);
    arg_uint32(1, &len);

    if (len == 0 || len % PGSIZE != 0)
        return (uint64)-1;

    // begin == 0 表示由内核自主寻找一块足够大的空间
    if (begin != 0 &&
        (begin % PGSIZE != 0 || begin < MMAP_BEGIN || begin >= MMAP_END ||
         len > MMAP_END - begin))
        return (uint64)-1;

    if (begin != 0)
    {
        uint64 end = begin + len;
        for (mmap_region_t *cur = myproc()->mmap; cur != NULL; cur = cur->next)
        {
            uint64 cur_end = cur->begin + (uint64)cur->npages * PGSIZE;
            if (begin < cur_end && cur->begin < end)
                return (uint64)-1;
        }
    }

    uint64 addr = uvm_mmap(begin, len / PGSIZE, PTE_R | PTE_W);
    return addr == 0 ? (uint64)-1 : addr;
}

/*
    解除一段内存映射
    uint64 start 起始地址
    uint32 len   范围 (字节, 需检查是否是page-aligned)
    成功返回0 失败返回-1
*/
uint64 sys_munmap()
{
    uint64 begin;
    uint32 len;

    arg_uint64(0, &begin);
    arg_uint32(1, &len);

    if (len == 0 || len % PGSIZE != 0 || begin % PGSIZE != 0)
        return (uint64)-1;

    if (begin < MMAP_BEGIN || begin >= MMAP_END || len > MMAP_END - begin)
        return (uint64)-1;

    return uvm_munmap(begin, len / PGSIZE) < 0 ? (uint64)-1 : 0;
}

/*
    打印一个字符串
    char *str
    成功返回0
*/
uint64 sys_print_str()
{
    char buf[STR_MAXLEN + 1];

    memset(buf, 0, sizeof(buf));
    arg_str(0, buf, STR_MAXLEN);
    buf[STR_MAXLEN] = '\0';

    printf("%s", buf);

    return 0;
}

/*
    打印一个32位整数
    int num
    成功返回0
*/
uint64 sys_print_int()
{
    uint64 num;

    arg_uint64(0, &num);
    printf("num = %d\n", (int)num);

    return 0;
}

/*
    进程复制
    返回子进程的pid
*/
uint64 sys_fork()
{
    return proc_fork();
}

/*
    等待子进程退出
    uint64 addr_exit_state
*/
uint64 sys_wait()
{
    uint64 addr;

    arg_uint64(0, &addr);

    return proc_wait(addr);
}

/*
    进程退出
    int exit_code
    不返回
*/
uint64 sys_exit()
{
    uint64 exit_code;

    arg_uint64(0, &exit_code);

    proc_exit((int)exit_code);

    // 正常情况下不会走到这里
    return 0;
}

/*
    让进程睡眠一段时间
    uint32 ntick (1个tick大约0.1秒)
    成功返回0
*/
uint64 sys_sleep()
{
    uint32 ntick;

    arg_uint32(0, &ntick);

#if TIMER_DEBUG
    uint64 before = timer_get_ticks();
    timer_wait(ntick);
    uint64 after = timer_get_ticks();
    printf("sleep(%d ticks): %d -> %d, delta = %d\n",
           (int)ntick, (int)before, (int)after, (int)(after - before));
#else
    timer_wait(ntick);
#endif

    return 0;
}

/*
    返回当前进程的pid
*/
uint64 sys_getpid()
{
    return myproc()->pid;
}

/*
    从data_bitmap申请1个block
    成功返回block序号, 失败返回-1
*/
uint64 sys_alloc_block()
{
    uint32 block_num = bitmap_alloc_block();
    return block_num == BLOCK_NUM_UNUSED ? (uint64)-1 : block_num;
}

/*
    向data_bitmap释放1个block
    uint32 block_num
*/
uint64 sys_free_block()
{
    uint32 block_num;
    arg_uint32(0, &block_num);
    bitmap_free_block(block_num);
    return 0;
}

/*
    从inode_bitmap申请1个inode
    成功返回inode序号, 失败返回-1
*/
uint64 sys_alloc_inode()
{
    uint32 inode_num = bitmap_alloc_inode();
    return inode_num == INVALID_INODE_NUM ? (uint64)-1 : inode_num;
}

/*
    向inode_bitmap释放1个inode
    uint32 inode_num
*/
uint64 sys_free_inode()
{
    uint32 inode_num;
    arg_uint32(0, &inode_num);
    bitmap_free_inode(inode_num);
    return 0;
}

/*
    输出目标bitmap的状态
    uint32 choose_bitmap (0->data_bitmap 1->inode_bitmap)
*/
uint64 sys_show_bitmap()
{
    uint32 choose_bitmap;
    arg_uint32(0, &choose_bitmap);
    if (choose_bitmap > 1)
        return (uint64)-1;
    bitmap_print(choose_bitmap == 0);
    return 0;
}

/*
    获取1个描述block的buffer
    uint32 block_num
    成功返回buffer地址, 失败返回-1
*/
uint64 sys_get_block()
{
    uint32 block_num;
    arg_uint32(0, &block_num);

    buffer_t *buf = buffer_get(block_num);
    return buf == NULL ? (uint64)-1 : (uint64)buf;
}

/*
    释放1个描述block的buffer
    uint64 addr_buf
*/
uint64 sys_put_block()
{
    uint64 addr_buf;
    arg_uint64(0, &addr_buf);

    buffer_put((buffer_t *)addr_buf);
    return 0;
}

/*
    将buf->data拷贝到用户空间
    uint64 addr_buf, uint64 addr_data
*/
uint64 sys_read_block()
{
    uint64 addr_buf, addr_data;
    arg_uint64(0, &addr_buf);
    arg_uint64(1, &addr_data);

    buffer_t *buf = (buffer_t *)addr_buf;
    uvm_copyout(myproc()->pgtbl, addr_data, (uint64)buf->data, BLOCK_SIZE);
    return 0;
}

/*
    将用户空间数据同步到buf->data并写入磁盘
    uint64 addr_buf, uint64 addr_data
*/
uint64 sys_write_block()
{
    uint64 addr_buf, addr_data;
    arg_uint64(0, &addr_buf);
    arg_uint64(1, &addr_data);

    buffer_t *buf = (buffer_t *)addr_buf;
    uvm_copyin(myproc()->pgtbl, (uint64)buf->data, addr_data, BLOCK_SIZE);
    buffer_write(buf);
    return 0;
}

/*
    输出buffer链表的状态
*/
uint64 sys_show_buffer()
{
    buffer_print_info();
    return 0;
}

/*
    释放非活跃链表中buffer持有的物理内存资源
    uint32 buffer_count
*/
uint64 sys_flush_buffer()
{
    uint32 buffer_count;
    arg_uint32(0, &buffer_count);
    buffer_freemem(buffer_count);
    return 0;
}

/*----------------------------- lab9 -----------------------------*/

static file_t *fd_to_file(uint64 fd)
{
    proc_t *p = myproc();
    if (p == NULL || fd >= N_OPEN_FILE_PER_PROC)
        return NULL;
    return p->open_file[fd];
}

static int alloc_fd(proc_t *p)
{
    for (int i = 0; i < N_OPEN_FILE_PER_PROC; i++)
        if (p->open_file[i] == NULL)
            return i;
    return -1;
}

/* uint64 path, uint32 open_mode -> fd 或 -1 */
uint64 sys_open()
{
    char path[STR_MAXLEN + 1];
    uint32 open_mode;

    memset(path, 0, sizeof(path));
    arg_str(0, path, STR_MAXLEN);
    path[STR_MAXLEN] = '\0';
    arg_uint32(1, &open_mode);

    file_t *file = file_open(path, open_mode);
    if (file == NULL)
        return (uint64)-1;

    proc_t *p = myproc();
    int fd = alloc_fd(p);
    if (fd < 0) {
        file_close(file);
        return (uint64)-1;
    }

    p->open_file[fd] = file;
    return (uint64)fd;
}

/* uint32 fd -> 0 或 -1 */
uint64 sys_close()
{
    uint32 fd;
    arg_uint32(0, &fd);

    proc_t *p = myproc();
    if (fd >= N_OPEN_FILE_PER_PROC || p->open_file[fd] == NULL)
        return (uint64)-1;

    file_close(p->open_file[fd]);
    p->open_file[fd] = NULL;
    return 0;
}

/* uint32 fd, uint32 len, void *addr -> 读到的字节数 */
uint64 sys_read()
{
    uint32 fd, len;
    uint64 addr;

    arg_uint32(0, &fd);
    arg_uint32(1, &len);
    arg_uint64(2, &addr);

    file_t *file = fd_to_file(fd);
    if (file == NULL)
        return (uint64)-1;

    return file_read(file, len, addr, true);
}

/* uint32 fd, uint32 len, void *addr -> 写入的字节数 */
uint64 sys_write()
{
    uint32 fd, len;
    uint64 addr;

    arg_uint32(0, &fd);
    arg_uint32(1, &len);
    arg_uint64(2, &addr);

    file_t *file = fd_to_file(fd);
    if (file == NULL)
        return (uint64)-1;

    return file_write(file, len, addr, true);
}

/* uint32 fd, uint32 offset, uint32 flag -> 新偏移或 -1 */
uint64 sys_lseek()
{
    uint32 fd, offset, flag;

    arg_uint32(0, &fd);
    arg_uint32(1, &offset);
    arg_uint32(2, &flag);

    file_t *file = fd_to_file(fd);
    if (file == NULL)
        return (uint64)-1;

    return file_lseek(file, offset, flag);
}

/* uint32 fd -> 新fd 或 -1 */
uint64 sys_dup()
{
    uint32 fd;
    arg_uint32(0, &fd);

    file_t *file = fd_to_file(fd);
    if (file == NULL)
        return (uint64)-1;

    proc_t *p = myproc();
    int newfd = alloc_fd(p);
    if (newfd < 0)
        return (uint64)-1;

    file_dup(file);
    p->open_file[newfd] = file;
    return (uint64)newfd;
}

/* uint32 fd, file_stat_t *user_stat -> 0 或 -1 */
uint64 sys_fstat()
{
    uint32 fd;
    uint64 user_stat;

    arg_uint32(0, &fd);
    arg_uint64(1, &user_stat);

    file_t *file = fd_to_file(fd);
    if (file == NULL)
        return (uint64)-1;

    return file_get_stat(file, user_stat);
}

/* uint32 fd, dentry_t *buf, uint32 len -> 字节数或 -1 */
uint64 sys_get_dentries()
{
    uint32 fd, len;
    uint64 buf;

    arg_uint32(0, &fd);
    arg_uint64(1, &buf);
    arg_uint32(2, &len);

    file_t *file = fd_to_file(fd);
    if (file == NULL || file->ip == NULL)
        return (uint64)-1;

    inode_lock(file->ip);
    uint32 ret = (uint32)-1;
    if (file->ip->disk_info.type == INODE_TYPE_DIR)
        ret = dentry_transmit(file->ip, buf, len, true);
    inode_unlock(file->ip);
    return ret;
}

/* char *path -> 0 或 -1 */
uint64 sys_mkdir()
{
    char path[STR_MAXLEN + 1];
    memset(path, 0, sizeof(path));
    arg_str(0, path, STR_MAXLEN);
    path[STR_MAXLEN] = '\0';

    inode_t *ip = path_create_inode(path, INODE_TYPE_DIR,
                                    INODE_MAJOR_DEFAULT, INODE_MINOR_DEFAULT);
    if (ip == NULL)
        return (uint64)-1;

    inode_put(ip);
    return 0;
}

/* char *path -> 0 或 -1 */
uint64 sys_chdir()
{
    char path[STR_MAXLEN + 1];
    memset(path, 0, sizeof(path));
    arg_str(0, path, STR_MAXLEN);
    path[STR_MAXLEN] = '\0';

    inode_t *ip = path_to_inode(path);
    if (ip == NULL)
        return (uint64)-1;

    inode_lock(ip);
    if (ip->disk_info.type != INODE_TYPE_DIR) {
        inode_unlock(ip);
        inode_put(ip);
        return (uint64)-1;
    }
    inode_unlock(ip);

    proc_t *p = myproc();
    inode_t *old = p->cwd;
    p->cwd = ip;
    if (old != NULL)
        inode_put(old);

    return 0;
}

/* 打印当前工作目录的绝对路径 */
uint64 sys_print_cwd()
{
    proc_t *p = myproc();
    char path[128];

    if (p->cwd == NULL)
        return (uint64)-1;

    if (inode_to_path(p->cwd, path, sizeof(path)) == 0)
        return (uint64)-1;

    printf("%s\n", path);
    return 0;
}

/* char *old_path, char *new_path -> 0 或 -1 */
uint64 sys_link()
{
    char old_path[STR_MAXLEN + 1], new_path[STR_MAXLEN + 1];

    memset(old_path, 0, sizeof(old_path));
    memset(new_path, 0, sizeof(new_path));
    arg_str(0, old_path, STR_MAXLEN);
    arg_str(1, new_path, STR_MAXLEN);
    old_path[STR_MAXLEN] = '\0';
    new_path[STR_MAXLEN] = '\0';

    return path_link(old_path, new_path);
}

/* char *path -> 0 或 -1 */
uint64 sys_unlink()
{
    char path[STR_MAXLEN + 1];
    memset(path, 0, sizeof(path));
    arg_str(0, path, STR_MAXLEN);
    path[STR_MAXLEN] = '\0';

    return path_unlink(path);
}

/* char *path, char **argv -> argc 或 -1 */
uint64 sys_exec()
{
    char path[STR_MAXLEN + 1];
    uint64 argv;

    memset(path, 0, sizeof(path));
    arg_str(0, path, STR_MAXLEN);
    path[STR_MAXLEN] = '\0';
    arg_uint64(1, &argv);

    return proc_exec(path, (char **)argv);
}

#include "../lab/method.h"

uint64 sys_lab_produce()
{
    uint32 ch = (uint32)myproc()->tf->a0;
    uint64 value = myproc()->tf->a1;
    return (uint64)lab_produce(ch, value);
}

/* 消费一个值；成功返回数据，失败返回 -1 */
uint64 sys_lab_consume()
{
    uint32 ch = (uint32)myproc()->tf->a0;
    uint64 value = 0;

    if (lab_consume(ch, &value) != 0)
        return (uint64)-1;
    return value;
}

/* 检查用户地址区间是否已映射、属于用户且可写；用于新实验系统调用 */
static bool user_range_writable(uint64 addr, uint32 len)
{
    struct proc *p = myproc();

    if (p == NULL)
        return false;
    if (len == 0)
        return true;
    if (addr >= VA_MAX || (uint64)len > VA_MAX - addr)
        return false;

    uint64 end = addr + len;
    for (uint64 va = addr & ~((uint64)PGSIZE - 1); va < end; va += PGSIZE) {
        pte_t *pte = vm_getpte(p->pgtbl, va, false);
        if (pte == NULL || !(*pte & PTE_V) ||
            !(*pte & PTE_U) || !(*pte & PTE_W))
            return false;
    }
    return true;
}

/* 拷贝通道状态快照到用户地址；成功返回 0，失败返回 -1 */
uint64 sys_lab_status()
{
    uint32 ch = (uint32)myproc()->tf->a0;
    uint64 user_addr = myproc()->tf->a1;
    struct proc *p = myproc();
    lab_status_t st;

    if (p == NULL || user_addr == 0)
        return (uint64)-1;
    if (!user_range_writable(user_addr, (uint32)sizeof(st)))
        return (uint64)-1;
    if (lab_status(ch, &st) != 0)
        return (uint64)-1;

    uvm_copyout(p->pgtbl, user_addr, (uint64)&st, sizeof(st));
    return 0;
}

uint64 sys_lab_trace_freeze()
{
    trace_freeze();
    return 0;
}

uint64 sys_lab_trace_export()
{
    return (uint64)trace_export();
}

uint64 sys_lab_checkpoint()
{
    uint64 tag = myproc()->tf->a0;
    uint64 value = myproc()->tf->a1;
    trace_here(LAB_EV_CHECKPOINT, 0, tag, value);
    return 0;
}

uint64 sys_lab_check_queue()
{
    return (uint64)lab_check_queue((uint32)myproc()->tf->a0);
}

uint64 sys_lab_ticks()
{
    return timer_get_ticks();
}

uint64 sys_lab_variant()
{
    return (uint64)LAB_VARIANT;
}

uint64 sys_lab_trace_enable()
{
    return (uint64)trace_set_enabled((int)myproc()->tf->a0);
}

uint64 sys_lab_yield()
{
    proc_yield();
    return 0;
}

uint64 sys_lab_generation()
{
    struct proc *p = myproc();
    if (p == NULL)
        return 0;
    return (uint64)p->generation;
}
