/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"
#include "../proc/mod.h"
#include "../mem/mod.h"

#define BACKSPACE 0x100
#define Ctrl(x) ((x) - '@')

static console_t cons;

void cons_init()
{
    spinlock_init(&cons.lk, "console");
    cons.read_idx = 0;
    cons.writ_idx = 0;
    cons.edit_idx = 0;
}

static void cons_putc(int c)
{
    if (c == BACKSPACE) {
        uart_putc_sync('\b');
        uart_putc_sync(' ');
        uart_putc_sync('\b');
    } else if (c == '\n') {
        uart_putc_sync('\r');
        uart_putc_sync('\n');
    } else {
        uart_putc_sync(c);
    }
}

/* 数据输出: src -> UART */
uint32 cons_write(uint32 len, uint64 src, bool is_user_src)
{
    char tmp[64];
    uint32 done = 0;
    proc_t *p = myproc();

    spinlock_acquire(&cons.lk);

    while (done < len) {
        uint32 n = MIN(len - done, sizeof(tmp));
        if (is_user_src)
            uvm_copyin(p->pgtbl, (uint64)tmp, src + done, n);
        else
            memmove(tmp, (void *)(src + done), n);

        for (uint32 i = 0; i < n; i++)
            cons_putc(tmp[i]);

        done += n;
    }

    spinlock_release(&cons.lk);
    return done;
}

/* 数据读取: cons.buf -> dst, 读到换行或len为止 */
uint32 cons_read(uint32 len, uint64 dst, bool is_user_dst)
{
    uint32 done = 0;
    proc_t *p = myproc();
    char c;

    spinlock_acquire(&cons.lk);

    while (done < len) {
        while (cons.read_idx == cons.writ_idx)
            proc_sleep(&cons.read_idx, &cons.lk);

        c = cons.buf[cons.read_idx++ % CONSOLE_INPUT_BUF];

        if (is_user_dst)
            uvm_copyout(p->pgtbl, dst + done, (uint64)&c, 1);
        else
            memmove((void *)(dst + done), &c, 1);

        done++;
        if (c == '\n')
            break;
    }

    spinlock_release(&cons.lk);
    return done;
}

/* 数据输入: UART -> cons.buf, 同时负责回显和行编辑 */
void cons_edit(int c)
{
    spinlock_acquire(&cons.lk);

    switch (c) {
    case Ctrl('U'):
        while (cons.edit_idx != cons.writ_idx &&
               cons.buf[(cons.edit_idx - 1) % CONSOLE_INPUT_BUF] != '\n') {
            cons.edit_idx--;
            cons_putc(BACKSPACE);
        }
        break;

    case Ctrl('H'):
    case '\x7f':
        if (cons.edit_idx != cons.writ_idx) {
            cons.edit_idx--;
            cons_putc(BACKSPACE);
        }
        break;

    default:
        if (c != 0 && cons.edit_idx - cons.read_idx < CONSOLE_INPUT_BUF) {
            if (c == '\r')
                c = '\n';

            cons_putc(c);
            cons.buf[cons.edit_idx++ % CONSOLE_INPUT_BUF] = (char)c;

            if (c == '\n' ||
                cons.edit_idx == cons.read_idx + CONSOLE_INPUT_BUF) {
                cons.writ_idx = cons.edit_idx;
                proc_wakeup(&cons.read_idx);
            }
        }
        break;
    }

    spinlock_release(&cons.lk);
}
