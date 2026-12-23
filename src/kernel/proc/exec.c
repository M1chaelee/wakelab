/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#include "../fs/mod.h"
#include "../mem/mod.h"
#include "../lib/mod.h"

#define EXEC_MAX_PH 16

static void safestrcpy(char *dst, const char *src, uint32 n)
{
    uint32 i = 0;
    if (n == 0)
        return;
    while (i + 1 < n && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* 把inode中[off, off+len)的代码/数据复制到已映射的用户页面 */
static void load_segment(inode_t *ip, pgtbl_t pgtbl,
                         uint64 off, uint64 va, uint64 len)
{
    uint64 done = 0;

    while (done < len) {
        uint64 page_va = ALIGN_DOWN(va + done, PGSIZE);
        uint64 page_off = (va + done) - page_va;
        uint64 n = PGSIZE - page_off;
        if (n > len - done)
            n = len - done;

        pte_t *pte = vm_getpte(pgtbl, page_va, false);
        assert(pte != NULL && (*pte & PTE_V), "load_segment: unmapped va");

        uint64 pa = PTE_TO_PA(*pte);
        if (inode_read_data(ip, (uint32)(off + done), (uint32)n,
                            (void *)(pa + page_off), false) != n)
            panic("load_segment: read failed");

        done += n;
    }
}

static int seg_perm(uint32 flags)
{
    int perm = PTE_R;
    if (flags & ELF_PROG_FLAG_WRITE)
        perm |= PTE_W;
    if (flags & ELF_PROG_FLAG_EXEC)
        perm |= PTE_X;
    return perm;
}

/* 按program header把各个LOAD段放入新地址空间, 返回新的heap_top */
static uint64 prepare_heap(pgtbl_t pgtbl, inode_t *ip, elf_header_t *eh)
{
    uint64 heap_top = USER_BASE;

    if (eh->ph_ent_num > EXEC_MAX_PH)
        return (uint64)-1;

    for (uint32 i = 0; i < eh->ph_ent_num; i++) {
        program_header_t ph;
        uint64 off = eh->ph_off + (uint64)i * eh->ph_ent_size;

        if (inode_read_data(ip, (uint32)off, sizeof(ph), &ph, false) != sizeof(ph))
            return (uint64)-1;
        if (ph.type != ELF_PROG_LOAD)
            continue;

        if (ph.file_size > ph.mem_size)
            return (uint64)-1;
        if (ph.va < USER_BASE || ph.va + ph.mem_size < ph.va ||
            ph.va + ph.mem_size > MMAP_BEGIN)
            return (uint64)-1;
        if (ph.va < heap_top)
            return (uint64)-1;   /* 段必须按地址递增且不重叠 */

        uint64 seg_end = ph.va + ph.mem_size;
        if (seg_end > heap_top)
            heap_top = uvm_heap_grow(pgtbl, heap_top, (uint32)(seg_end - heap_top),
                                     seg_perm(ph.flags));
        if (heap_top != seg_end)
            return (uint64)-1;

        if (ph.file_size != 0)
            load_segment(ip, pgtbl, ph.off, ph.va, ph.file_size);
    }

    return heap_top;
}

/*
    在用户栈上布置argv, 返回argc和指向指针数组的sp.
    字符串来自旧地址空间old_pgtbl.
*/
static uint64 prepare_stack(pgtbl_t new_pgtbl, pgtbl_t old_pgtbl,
                            uint64 argv_user, int *argc_out)
{
    uint64 sp = TRAPFRAME;
    uint64 base = TRAPFRAME - PGSIZE;
    uint64 argp[ELF_MAXARGS + 1];
    char tmp[ELF_MAXARG_LEN];
    int argc = 0;

    /* 读取用户态argv指针数组 */
    for (;;) {
        if (argc >= ELF_MAXARGS)
            return (uint64)-1;

        uint64 ptr;
        uvm_copyin(old_pgtbl, (uint64)&ptr, argv_user + (uint64)argc * sizeof(uint64),
                   sizeof(uint64));
        if (ptr == 0)
            break;
        argp[argc++] = ptr;
    }

    uint64 stack_page = (uint64)pmem_alloc(false);
    if (stack_page == 0)
        return (uint64)-1;
    vm_mappages(new_pgtbl, base, stack_page, PGSIZE, PTE_R | PTE_W | PTE_U);

    /* 从高地址向低地址放参数字符串 */
    for (int i = 0; i < argc; i++) {
        uvm_copyin_str(old_pgtbl, (uint64)tmp, argp[i], sizeof(tmp));
        tmp[sizeof(tmp) - 1] = '\0';

        uint32 len = strlen(tmp) + 1;
        sp -= ALIGN_UP(len, 16);
        if (sp < base)
            return (uint64)-1;

        uvm_copyout(new_pgtbl, sp, (uint64)tmp, len);
        argp[i] = sp;
    }

    /* 放指针数组, 末尾NULL */
    argp[argc] = 0;
    uint32 arr_len = (uint32)((argc + 1) * sizeof(uint64));
    sp -= ALIGN_UP(arr_len, 16);
    if (sp < base)
        return (uint64)-1;

    uvm_copyout(new_pgtbl, sp, (uint64)argp, arr_len);
    *argc_out = argc;
    return sp;
}

/*
    用path对应的ELF文件替换当前进程的用户地址空间.
    成功返回argc, 失败返回-1.
*/
int proc_exec(char *path, char **argv)
{
    proc_t *p = myproc();
    if (p == NULL || path == NULL || argv == NULL)
        return -1;

    inode_t *ip = path_to_inode(path);
    if (ip == NULL)
        return -1;

    inode_lock(ip);

    elf_header_t eh;
    if (inode_read_data(ip, 0, sizeof(eh), &eh, false) != sizeof(eh) ||
        eh.magic != ELF_MAGIC) {
        inode_unlock(ip);
        inode_put(ip);
        return -1;
    }

    /* 建立全新的页表和trapframe, 失败时不影响旧地址空间 */
    trapframe_t *new_tf = (trapframe_t *)pmem_alloc(true);
    if (new_tf == NULL) {
        inode_unlock(ip);
        inode_put(ip);
        return -1;
    }
    memset(new_tf, 0, PGSIZE);

    pgtbl_t new_pgtbl = proc_pgtbl_init((uint64)new_tf);

    uint64 new_heap_top = prepare_heap(new_pgtbl, ip, &eh);
    if (new_heap_top == (uint64)-1)
        goto fail;

    int argc = 0;
    uint64 sp = prepare_stack(new_pgtbl, p->pgtbl, (uint64)argv, &argc);
    if (sp == (uint64)-1)
        goto fail;

    /* 切换地址空间 */
    pgtbl_t old_pgtbl = p->pgtbl;
    trapframe_t *old_tf = p->tf;

    p->pgtbl = new_pgtbl;
    p->tf = new_tf;
    p->heap_top = new_heap_top;
    p->heap_bottom = new_heap_top;
    p->ustack_npage = 1;
    p->mmap_hint = MMAP_BEGIN;

    /* 旧mmap元数据全部归还 */
    while (p->mmap != NULL) {
        mmap_region_t *next = p->mmap->next;
        mmap_region_free(p->mmap);
        p->mmap = next;
    }

    /* 新进程的返回现场 */
    p->tf->user_to_kern_epc = eh.entry;
    p->tf->sp = sp;
    p->tf->a0 = argc;
    p->tf->a1 = sp;

    char *base = path;
    for (char *cp = path; *cp; cp++)
        if (*cp == '/')
            base = cp + 1;
    safestrcpy(p->name, base, sizeof(p->name));

    /* 旧页表和其中的trapframe、用户页全部释放 */
    if (old_pgtbl != NULL)
        uvm_destroy_pgtbl(old_pgtbl);
    (void)old_tf;

    inode_unlock(ip);
    inode_put(ip);
    return argc;

fail:
    uvm_destroy_pgtbl(new_pgtbl);
    inode_unlock(ip);
    inode_put(ip);
    return -1;
}
