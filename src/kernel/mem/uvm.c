/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#define PGROUNDUP(addr)   ALIGN_UP((addr), PGSIZE)
#define PGROUNDDOWN(addr) ALIGN_DOWN((addr), PGSIZE)


/*--------------------part-1: 关于内核空间<->用户空间的数据传递--------------------*/

// 用户态地址空间[src, src+len) 拷贝至 内核态地址空间[dst, dst+len)
// 注意: src dst 不一定是 page-aligned
void uvm_copyin(pgtbl_t pgtbl, uint64 dst, uint64 src, uint32 len)
{
    uint64 copied = 0;

    assert(src <= VA_MAX && len <= VA_MAX - src, "uvm_copyin: src out of range");

    while(copied < len){
        uint64 va = src + copied;
        uint64 page_va = PGROUNDDOWN(va);

        uint64 offset = va - page_va;
        uint64 n = PGSIZE - offset;

        //越界
        if (n > (uint64)(len - copied)) n = (uint64)(len - copied);

        pte_t *pte = vm_getpte(pgtbl, page_va,false);
        assert(pte != NULL, "uvm_copyin: pte is NULL");
        assert((*pte & (PTE_V | PTE_U | PTE_R)) == (PTE_V | PTE_U | PTE_R),
               "uvm_copyin: pte is not readable");

        memmove((void *)(dst + copied), (void *)(PTE_TO_PA(*pte) + offset), n);

        copied += n;
    }
}

// 内核态地址空间[src, src+len） 拷贝至 用户态地址空间[dst, dst+len)
// 注意: src dst 不一定是 page-aligned
void uvm_copyout(pgtbl_t pgtbl, uint64 dst, uint64 src, uint32 len)
{
    uint64 copied = 0;

    assert(dst <= VA_MAX && len <= VA_MAX - dst, "uvm_copyout: dst out of range");

    while (copied < len)
    {
        uint64 va = dst + copied;
        uint64 page_va = PGROUNDDOWN(va);
        uint64 offset = va - page_va;
        uint64 n = PGSIZE - offset;
        //越界
        if (n > (uint64)(len - copied)) n = (uint64)(len - copied);

        pte_t *pte = vm_getpte(pgtbl, page_va,false);
        assert(pte != NULL, "uvm_copyout: pte is NULL");
        assert((*pte & (PTE_V | PTE_U | PTE_W)) == (PTE_V | PTE_U | PTE_W),
               "uvm_copyout: pte is not writable");

        memmove((void *)(PTE_TO_PA(*pte) + offset), (void *)(src + copied), n);
        copied += n;
    }

}

// 用户态字符串拷贝到内核态
// 最多拷贝maxlen字节, 中途遇到'\0'则终止
// 注意: src dst 不一定是 page-aligned
void uvm_copyin_str(pgtbl_t pgtbl, uint64 dst, uint64 src, uint32 maxlen)
{
    uint64 copied = 0;

    assert(src <= VA_MAX && maxlen <= VA_MAX - src, "uvm_copyin_str: src out of range");

    while (copied < maxlen)
    {
        uint64 va = src + copied;
        uint64 page_va = PGROUNDDOWN(va);
        uint64 offset = va - page_va;
        uint64 n = PGSIZE - offset;

        if(n > (uint64)(maxlen - copied)) n = (uint64)(maxlen - copied);

        pte_t *pte = vm_getpte(pgtbl, page_va,false);
        assert(pte != NULL, "uvm_copyin_str: pte is NULL");
        assert((*pte & (PTE_V | PTE_U | PTE_R)) == (PTE_V | PTE_U | PTE_R),
               "uvm_copyin_str: pte is not readable");

        char *user = (char *)(PTE_TO_PA(*pte) + offset);
        char *kern = (char *)(dst + copied);

        // 检查是否遇到'\0'
        for(uint64 i = 0; i < n; i++){
            kern[i] = user[i];
            if(user[i] == '\0'){
                return;
            }
        }
        copied += n;
    }

}

/*--------------------part-2: mmap_region相关--------------------*/

// 打印以mmap为首的mmap链
// for debug
void uvm_show_mmaplist(mmap_region_t *mmap)
{
    mmap_region_t *tmp = mmap;
    printf("\nalloced mmap_space:\n");
    if (tmp == NULL)
        printf("empty\n");
    while (tmp != NULL)
    {
        printf("alloced mmap_region: %p ~ %p\n", tmp->begin, tmp->begin + tmp->npages * PGSIZE);
        tmp = tmp->next;
    }
}

// 两个 mmap_region 区域合并
// 注意: 保留一个 释放一个 不操作 next 指针
// 由uvm_mmap调用
static void mmap_merge(mmap_region_t *mmap_1, mmap_region_t *mmap_2, bool keep_mmap_1)
{
    // 确保有效和紧临
    assert(mmap_1 != NULL && mmap_2 != NULL, "mmap_merge: NULL");
    assert(mmap_1->begin + mmap_1->npages * PGSIZE == mmap_2->begin, "mmap_merge: check fail");

    // merge
    if (keep_mmap_1) {
        mmap_1->npages += mmap_2->npages;
        mmap_region_free(mmap_2);
    } else {
        mmap_2->begin -= mmap_1->npages * PGSIZE;
        mmap_2->npages += mmap_1->npages;
        mmap_region_free(mmap_1);
    }
}

static uint64 uvm_mmap_find_from(mmap_region_t *head_mmap, uint64 len, uint64 start,
                                 mmap_region_t **p_last_mmap, mmap_region_t **p_tmp_mmap)
{
    uint64 begin = start;
    mmap_region_t *prev = NULL;
    mmap_region_t *cur = head_mmap;

    *p_last_mmap = NULL;
    *p_tmp_mmap = NULL;

    while (cur != NULL)
    {
        uint64 cur_end = cur->begin + (uint64)cur->npages * PGSIZE;

        if (cur_end <= begin)
        {
            prev = cur;
            cur = cur->next;
            continue;
        }

        if (cur->begin >= begin && begin + len <= cur->begin)
        {
            *p_last_mmap = prev;
            *p_tmp_mmap = cur;
            return begin;
        }

        begin = cur_end;
        prev = cur;
        cur = cur->next;
    }

    if (begin + len <= MMAP_END)
    {
        *p_last_mmap = prev;
        *p_tmp_mmap = NULL;
        return begin;
    }

    return 0;
}

// 寻找一块足够大的区域(len), 作为 mmap_region
// 由uvm_mmap调用(处理begin==0的情况)
// 成功返回begin, 失败返回0
static uint64 uvm_mmap_find(mmap_region_t *head_mmap, uint64 len, uint64 hint,
                            mmap_region_t **p_last_mmap, mmap_region_t **p_tmp_mmap)
{
    if (hint < MMAP_BEGIN || hint >= MMAP_END)
        hint = MMAP_BEGIN;

    uint64 begin = uvm_mmap_find_from(head_mmap, len, hint, p_last_mmap, p_tmp_mmap);

    if (begin == 0 && hint != MMAP_BEGIN)
        begin = uvm_mmap_find_from(head_mmap, len, MMAP_BEGIN, p_last_mmap, p_tmp_mmap);

    return begin;
}

// 在用户页表和进程mmap链里新增mmap区域 [begin, begin + npages * PGSIZE)
// 调用者保证begin是page-aligned的, 页面权限为perm
// 注意: 如果start==0, 意味着需要内核自主找一块足够大的空间
// 失败返回0
uint64 uvm_mmap(uint64 begin, uint32 npages, int perm)
{
    proc_t *p = myproc();
    uint64 len = (uint64)npages * PGSIZE;
    mmap_region_t *prev = NULL;
    mmap_region_t *next = NULL;

    assert(npages > 0, "uvm_mmap: npages == 0");

    if (begin == 0)
    {
        begin = uvm_mmap_find(p->mmap, len, p->mmap_hint, &prev, &next);
        if (begin == 0)
            return 0;
    }
    else
    {
        assert(begin % PGSIZE == 0, "uvm_mmap: begin is not page-aligned");
        assert(begin >= MMAP_BEGIN && begin < MMAP_END && len <= MMAP_END - begin,
               "uvm_mmap: begin is out of range");

        next = p->mmap;
        while (next != NULL && next->begin < begin)
        {
            prev = next;
            next = next->next;
        }

        if (prev != NULL)
            assert(prev->begin + (uint64)prev->npages * PGSIZE <= begin,
                   "uvm_mmap: overlap with previous region");
        if (next != NULL)
            assert(begin + len <= next->begin,
                   "uvm_mmap: overlap with next region");
    }

    mmap_region_t *node = mmap_region_alloc();
    if (node == NULL)
        return 0;

    for (uint32 i = 0; i < npages; i++)
    {
        uint64 pa = (uint64)pmem_alloc(false);
        vm_mappages(p->pgtbl, begin + (uint64)i * PGSIZE, pa, PGSIZE, perm | PTE_U);
    }

    node->begin = begin;
    node->npages = npages;
    node->next = next;

    if (prev == NULL)
        p->mmap = node;
    else
        prev->next = node;

    if (prev != NULL && prev->begin + (uint64)prev->npages * PGSIZE == node->begin)
    {
        mmap_region_t *after = node->next;
        mmap_merge(prev, node, true);
        prev->next = after;
        node = prev;
    }

    if (node->next != NULL &&
        node->begin + (uint64)node->npages * PGSIZE == node->next->begin)
    {
        mmap_region_t *after = node->next->next;
        mmap_merge(node, node->next, true);
        node->next = after;
    }

    p->mmap_hint = begin + len;

    return begin;
}


// 在用户页表和进程mmap链里释放mmap区域 [begin, begin + npages * PGSIZE)
// 失败返回-1
int uvm_munmap(uint64 begin, uint32 npages)
{
    proc_t *p = myproc();
    uint64 len = (uint64)npages * PGSIZE;
    uint64 end = begin + len;

    assert(npages > 0, "uvm_munmap: npages == 0");
    assert(begin % PGSIZE == 0, "uvm_munmap: begin is not page-aligned");
    assert(begin >= MMAP_BEGIN && begin < MMAP_END && len <= MMAP_END - begin,
           "uvm_munmap: begin is out of range");

    mmap_region_t *right = NULL;
    for (mmap_region_t *cur = p->mmap; cur != NULL; cur = cur->next)
    {
        uint64 cur_end = cur->begin + (uint64)cur->npages * PGSIZE;
        if (cur->begin < begin && cur_end > end)
        {
            right = mmap_region_alloc();
            if (right == NULL)
                return -1;
            break;
        }
    }

    vm_unmappages(p->pgtbl, begin, len, true);

    mmap_region_t *prev = NULL;
    mmap_region_t *cur = p->mmap;

    while (cur != NULL)
    {
        uint64 cur_begin = cur->begin;
        uint64 cur_end = cur_begin + (uint64)cur->npages * PGSIZE;
        mmap_region_t *next = cur->next;

        if (cur_end <= begin || cur_begin >= end)
        {
            prev = cur;
            cur = next;
            continue;
        }

        if (cur_begin >= begin && cur_end <= end)
        {
            if (prev == NULL)
                p->mmap = next;
            else
                prev->next = next;

            mmap_region_free(cur);
            cur = next;
            continue;
        }

        if (cur_begin < begin && cur_end > end)
        {
            right->begin = end;
            right->npages = (uint32)((cur_end - end) / PGSIZE);
            right->next = next;

            cur->npages = (uint32)((begin - cur_begin) / PGSIZE);
            cur->next = right;
            break;
        }

        if (cur_begin < begin)
        {
            cur->npages = (uint32)((begin - cur_begin) / PGSIZE);
            prev = cur;
            cur = next;
            continue;
        }

        cur->begin = end;
        cur->npages = (uint32)((cur_end - end) / PGSIZE);
        break;
    }

    p->mmap_hint = begin;
    return 0;
}

/*------------------part-3: 用户空间heap和stack管理相关------------------*/

// 用户堆空间增加, 返回新的堆顶地址 (注意栈顶最大值限制)
uint64 uvm_heap_grow(pgtbl_t pgtbl, uint64 cur_heap_top, uint32 len, int perm)
{
    uint64 new_heap_top = cur_heap_top + len;

    assert(new_heap_top <= MMAP_BEGIN, "uvm_heap_grow: new_heap_top is out of range");

    uint64 old_page = PGROUNDUP(cur_heap_top);
    uint64 new_page = PGROUNDUP(new_heap_top);

    for(uint64 va = old_page;va < new_page;va += PGSIZE){
        uint64 pa = (uint64)pmem_alloc(false);
        vm_mappages(pgtbl, va, pa,PGSIZE,perm|PTE_U);
    }

    return new_heap_top;
}

// 用户堆空间减少, 返回新的堆顶地址
uint64 uvm_heap_ungrow(pgtbl_t pgtbl, uint64 cur_heap_top, uint32 len)
{
    assert(cur_heap_top >= len,"uvm_heap_ungrow: cur_heap_top is len");

    uint64 new_heap_top = cur_heap_top - len;

    assert(new_heap_top >= USER_BASE + PGSIZE,"uvm_heap_ungrow:below user image");

    uint64 old_page = PGROUNDUP(cur_heap_top);
    uint64 new_page = PGROUNDUP(new_heap_top);

    if(new_page < old_page) vm_unmappages(pgtbl,new_page,old_page-new_page,true);

    return new_heap_top;
}

// 处理函数栈增长导致的page fault事件
// 成功返回new_ustack_npage，失败返回-1
uint64 uvm_ustack_grow(pgtbl_t pgtbl, uint64 old_ustack_npage, uint64 fault_addr)
{
    uint64 stack_top = TRAPFRAME;
    uint64 old_bottom = stack_top - old_ustack_npage * PGSIZE;

    if (fault_addr >= stack_top || fault_addr >= old_bottom || fault_addr < MMAP_END)
        return (uint64)-1;

    uint64 fault_page = PGROUNDDOWN(fault_addr);
    uint64 new_ustack_npage = (stack_top - fault_page) / PGSIZE;

    if (new_ustack_npage <= old_ustack_npage)
        return (uint64)-1;

    uint64 max_npage = old_ustack_npage + 16;
    if (new_ustack_npage > max_npage)
        new_ustack_npage = max_npage;

    uint64 start = stack_top - new_ustack_npage * PGSIZE;
    for (uint64 va = start; va < old_bottom; va += PGSIZE)
    {
        uint64 pa = (uint64)pmem_alloc(false);
        vm_mappages(pgtbl, va, pa, PGSIZE, PTE_R | PTE_W | PTE_U);
    }

    return new_ustack_npage;
}

/*----------------------part-4: 用户页表管理相关----------------------*/

// 递归释放 页表占用的物理页 和 页表管理的物理页
// ps: 顶级页表level = 3
static void destroy_pgtbl(pgtbl_t pgtbl, uint32 level)
{
    int entries = PGSIZE / sizeof(pte_t);

    for(int i =0;i < entries;i++)
    {
        if(!(pgtbl[i] & PTE_V)) continue;

        if(level == 1){
            pmem_free(PTE_TO_PA(pgtbl[i]), false);
        }
        else{
            uint64 child = PTE_TO_PA(pgtbl[i]);
            destroy_pgtbl((pgtbl_t)child, level - 1);
            pmem_free(child, true);
        }
    }
}

// 页表销毁
void uvm_destroy_pgtbl(pgtbl_t pgtbl)
{
    pte_t *pte = vm_getpte(pgtbl,TRAPFRAME,false);
    if(pte != NULL && (*pte) & PTE_V){
        uint64 pa = PTE_TO_PA(*pte);
        *pte = 0;
        pmem_free(pa,true);
    }

    pte = vm_getpte(pgtbl,TRAMPOLINE,false);
    if(pte != NULL) *pte = 0;

    destroy_pgtbl(pgtbl, 3);

    pmem_free((uint64)pgtbl,true);
}

// 连续虚拟空间的复制
// 在uvm_copy_pgtbl中使用
static void copy_range(pgtbl_t old, pgtbl_t new, uint64 begin, uint64 end)
{
    uint64 va, pa, page;
    int flags;
    pte_t *pte;

    for (va = begin; va < end; va += PGSIZE)
    {
        pte = vm_getpte(old, va, false);
        assert(pte != NULL, "uvm_copy_pgtbl: pte == NULL");
        assert((*pte) & PTE_V, "uvm_copy_pgtbl: pte not valid");

        pa = (uint64)PTE_TO_PA(*pte);
        flags = (int)PTE_FLAGS(*pte);

        page = (uint64)pmem_alloc(false);
        memmove((char *)page, (const char *)pa, PGSIZE);
        vm_mappages(new, va, page, PGSIZE, flags);
    }
}

// 拷贝页表 (拷贝并不包括 trapframe 和 trampoline)
// 拷贝的页表管理的物理页是原来页表的复制品
void uvm_copy_pgtbl(pgtbl_t old, pgtbl_t new, uint64 heap_top, uint64 ustack_npage, mmap_region_t *mmap)
{
    copy_range(old, new, USER_BASE, heap_top);

    copy_range(old, new, TRAPFRAME - ustack_npage * PGSIZE, TRAPFRAME);

    for (mmap_region_t *cur = mmap; cur != NULL; cur = cur->next)
    {
        uint64 end = cur->begin + (uint64)cur->npages * PGSIZE;
        copy_range(old, new, cur->begin, end);
    }

}
