/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"

// CLINT与PLIC占用的寄存器空间大小(参考QEMU virt机器)
#define CLINT_REG_SIZE 0x10000
#define PLIC_REG_SIZE 0x400000

// 内核页表
static pgtbl_t kernel_pgtbl;

// in trap/trampoline.S
extern char trampoline[];

// 根据pagetable,找到va对应的pte
// 若设置alloc=true 则在PTE无效时尝试申请一个物理页
// 成功返回PTE, 失败返回NULL
// 提示：使用 VA_TO_VPN + PTE_TO_PA + PA_TO_PTE
pte_t *vm_getpte(pgtbl_t pgtbl, uint64 va, bool alloc)
{
    // pgtbl == NULL 表示调用者(如virtio驱动)需要使用内核页表做地址翻译
    if (pgtbl == NULL)
        pgtbl = kernel_pgtbl;
    if (pgtbl == NULL || va >= VA_MAX)
        return NULL;

    pgtbl_t cur = pgtbl;
    pte_t *pte = NULL;

    // 从顶级页表(level-2)逐级走到低级页表(level-0)
    for (int level = 2; level >= 0; level--)
    {
        pte = &cur[VA_TO_VPN(va, level)];

        // 最低一级的PTE管理的是普通物理页, 有效与否都要返回它的地址
        if (level == 0)
            break;

        if (!(*pte & PTE_V))
        {
            // 中间级页表还不存在: 不允许申请就只能失败了
            if (!alloc)
                return NULL;

            // pmem_alloc返回的物理页已经清零, 可以当作空的页表使用
            pgtbl_t next = (pgtbl_t)pmem_alloc(true);

            // 页表页的标志位中R W X全为0, 只有PTE_V有效
            *pte = PA_TO_PTE((uint64)next) | PTE_V;
        }
        else
        {
            // 有效的中间级PTE必须指向下一级页表, 而不是一个大页
            assert(PTE_CHECK(*pte), "vm_getpte: middle pte is not a pgtbl page");
        }

        cur = (pgtbl_t)PTE_TO_PA(*pte);
    }

    return pte;
}

// 在pgtbl中建立 [va, va + len) -> [pa, pa + len) 的映射
// 本质是找到va在页表对应位置的pte并修改它
// 检查: va pa 应当是 page-aligned, len(字节数) > 0, va + len <= VA_MAX
// 注意: perm 应该如何使用
void vm_mappages(pgtbl_t pgtbl, uint64 va, uint64 pa, uint64 len, int perm)
{
    assert(pgtbl != NULL, "vm_mappages: pgtbl is null");
    assert(va % PGSIZE == 0, "vm_mappages: va is not page-aligned");
    assert(pa % PGSIZE == 0, "vm_mappages: pa is not page-aligned");
    assert(len > 0, "vm_mappages: len is zero");
    // 写成减法是为了防止va + len溢出后绕过检查
    assert(len <= VA_MAX - va, "vm_mappages: va + len out of range");
    // R W X全为0的PTE是页表页的编码, 不能作为一个普通页的映射
    assert((perm & (PTE_R | PTE_W | PTE_X)) != 0, "vm_mappages: perm has no R/W/X");

    // len不一定是页的整数倍, 不足一页的也算一页, 所以向上取整
    uint64 pages = (len + PGSIZE - 1) / PGSIZE;

    for (uint64 i = 0; i < pages; i++)
    {
        uint64 cur_va = va + i * PGSIZE, cur_pa = pa + i * PGSIZE;
        pte_t *pte = vm_getpte(pgtbl, cur_va, true);
        assert(pte != NULL, "vm_mappages: vm_getpte fail");

        // 允许把同一个物理页重复映射到同一个va上(用于修改权限)
        // 但一个va不能同时指向两个不同的物理页
        assert(!(*pte & PTE_V) || PTE_TO_PA(*pte) == cur_pa, "vm_mappages: remap to another page");

        *pte = PA_TO_PTE(cur_pa) | PTE_FLAGS(perm) | PTE_V;
    }
}

// 解除pgtbl中[va, va+len)区域的映射
// 如果freeit == true则释放对应物理页, 默认是用户的物理页
void vm_unmappages(pgtbl_t pgtbl, uint64 va, uint64 len, bool freeit)
{
    assert(pgtbl != NULL, "vm_unmappages: pgtbl is null");
    assert(va % PGSIZE == 0, "vm_unmappages: va is not page-aligned");
    assert(len > 0, "vm_unmappages: len is zero");
    assert(len <= VA_MAX - va, "vm_unmappages: va + len out of range");

    uint64 pages = (len + PGSIZE - 1) / PGSIZE;

    for (uint64 i = 0; i < pages; i++)
    {
        pte_t *pte = vm_getpte(pgtbl, va + i * PGSIZE, false);

        // 这段虚拟地址本来就没有映射(中间级页表都没有), 直接跳过
        // 因此重复解映射同一段地址也是安全的
        if (pte == NULL || !(*pte & PTE_V))
            continue;

        uint64 pa = PTE_TO_PA(*pte);

        // 只清掉叶子PTE, 页表页不回收(页表的释放函数还没实现)
        // 这样下次还能通过vm_getpte找到这个PTE的位置
        *pte = 0;

        // 释放的是被映射的物理页, 按用户的物理页归还
        if (freeit)
            pmem_free(pa, false);
    }
}

// 完成UART、CLINT、PLIC、内核代码区、内核数据区、可分配区域、trampoline、内核栈的页表映射
// 相当于部分填充kernel_pgtbl
void kvm_init()
{
    // 页表本身也是一个4KB物理页, 由pmem_alloc返回时已经清零
    kernel_pgtbl = (pgtbl_t)pmem_alloc(true);

    // 硬件寄存器区域: 这些地址与物理内存无关, 是QEMU保留的"假地址"
    // 只能读写不能执行, 虚拟地址等于物理地址(直接映射)
    vm_mappages(kernel_pgtbl, UART_BASE, UART_BASE, PGSIZE, PTE_R | PTE_W);
    vm_mappages(kernel_pgtbl, CLINT_BASE, CLINT_BASE, CLINT_REG_SIZE, PTE_R | PTE_W);
    vm_mappages(kernel_pgtbl, PLIC_BASE, PLIC_BASE, PLIC_REG_SIZE, PTE_R | PTE_W);

    // virtio磁盘的MMIO寄存器区域
    vm_mappages(kernel_pgtbl, VIRTIO_BASE, VIRTIO_BASE, PGSIZE, PTE_R | PTE_W);

    // 内核代码区: 可读可执行
    vm_mappages(kernel_pgtbl, KERNEL_BASE, KERNEL_BASE, (uint64)KERNEL_DATA - KERNEL_BASE, PTE_R | PTE_X);

    // 内核数据区 + 可分配区域: 可读可写
    // 一次映射完, 页表页自身以及之后pmem_alloc得到的页都落在这一段里
    vm_mappages(kernel_pgtbl, (uint64)KERNEL_DATA, (uint64)KERNEL_DATA, (uint64)ALLOC_END - (uint64)KERNEL_DATA, PTE_R | PTE_W);

    // 跳板页: 用户态/内核态切换时执行的公共代码
    // 内核页表和用户页表都把它映射到同一个虚拟地址 TRAMPOLINE
    // 只给 S-mode 使用, 所以不加 PTE_U
    vm_mappages(kernel_pgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

    // 每个进程槽位都需要一个彼此独立的内核栈
    // KSTACK(procid)是栈顶, 栈向低地址增长; 每个槽位预留2页, 这里映射栈顶那一页
    // 各进程的内核栈必须不同: 调度切换时sp会指向另一个进程的栈,
    // 如果共用, 两个进程的内核执行流会互相踩踏
    for (int i = 0; i < N_PROC; i++)
    {
        uint64 kstack_pa = (uint64)pmem_alloc(true);
        vm_mappages(kernel_pgtbl, KSTACK(i) - PGSIZE, kstack_pa, PGSIZE, PTE_R | PTE_W);
    }
}

// 每个CPU都需要调用, 从不使用页表切换到使用内核页表
// 切换后需要刷新TLB里面的缓存
void kvm_inithart()
{
    // 在kvm_init之前切换的话, satp会指向一个不存在的页表, 后果是直接崩掉
    assert(kernel_pgtbl != NULL, "kvm_inithart: kernel_pgtbl is not ready");

    w_satp(MAKE_SATP(kernel_pgtbl));
    sfence_vma();
}

// 输出页表内容(for debug)
void vm_print(pgtbl_t pgtbl)
{
    // 顶级页表，次级页表，低级页表
    pgtbl_t pgtbl_2 = pgtbl, pgtbl_1 = NULL, pgtbl_0 = NULL;
    pte_t pte;

    printf("level-2 pgtbl: pa = %p\n", pgtbl_2);
    for (int i = 0; i < PGSIZE / sizeof(pte_t); i++)
    {
        pte = pgtbl_2[i];
        if (!((pte)&PTE_V))
            continue;
        assert(PTE_CHECK(pte), "vm_print: pte check fail (1)");
        pgtbl_1 = (pgtbl_t)PTE_TO_PA(pte);
        printf(".. level-1 pgtbl %d: pa = %p\n", i, pgtbl_1);

        for (int j = 0; j < PGSIZE / sizeof(pte_t); j++)
        {
            pte = pgtbl_1[j];
            if (!((pte)&PTE_V))
                continue;
            assert(PTE_CHECK(pte), "vm_print: pte check fail (2)");
            pgtbl_0 = (pgtbl_t)PTE_TO_PA(pte);
            printf(".. .. level-0 pgtbl %d: pa = %p\n", j, pgtbl_0);

            for (int k = 0; k < PGSIZE / sizeof(pte_t); k++)
            {
                pte = pgtbl_0[k];
                if (!((pte)&PTE_V))
                    continue;
                assert(!PTE_CHECK(pte), "vm_print: pte check fail (3)");
                printf(".. .. .. physical page %d: pa = %p flags = %d\n", k, (uint64)PTE_TO_PA(pte), (int)PTE_FLAGS(pte));
            }
        }
    }
}
