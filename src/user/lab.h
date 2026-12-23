#ifndef __LAB_H__
#define __LAB_H__

/* WakeLab 实验程序的公共辅助函数（每个用户程序单独编译，inline 避免未用告警） */

#include "help.h"
#include "sys.h"

static inline int lab_view_status(uint32 ch, lab_status_view_t *st)
{
    return (int)sys_lab_status(ch, st);
}

static inline void lab_fail(const char *msg)
{
    fprintf(STDERR, "LAB_FAIL %s\n", msg);
    sys_exit(1);
}

static inline void lab_require(int ok, const char *msg)
{
    if (!ok)
        lab_fail(msg);
}

/* 本课程固定 32 个进程槽。状态查询不改变以下计数。 */
static inline void lab_check_cost(lab_status_view_t *st, uint64 wakes, uint64 ready)
{
    lab_require(st->variant == sys_lab_variant(), "variant mismatch");
    lab_require(st->wakes == wakes && st->wake_ready == ready, "wake_all counts");
    if (st->variant == 10)
        lab_require(st->slot_scans == 32 * wakes && !st->waiter_visits, "B1 scans");
    else
        lab_require(!st->slot_scans && st->waiter_visits == ready, "W1 visits");
}

/* 在限定轮数内等待通道的等待者数量达到 want */
static inline int lab_wait_waiters(uint32 ch, uint64 want, uint32 rounds)
{
    lab_status_view_t st;

    for (uint32 i = 0; i < rounds; i++) {
        if (lab_view_status(ch, &st) != 0)
            return -1;
        if (st.waiters == want)
            return 0;
        sys_sleep(1);
    }
    return -1;
}

static inline int64 lab_yield(void)
{
    return syscall(SYS_lab_yield);
}

static inline uint32 lab_parse_u32(const char *s)
{
    uint32 n = 0;

    while (*s >= '0' && *s <= '9') {
        n = n * 10 + (uint32)(*s - '0');
        s++;
    }
    return n;
}

/* 单次 sys_write 输出整行：内核写控制台期间关中断，
 * 避免 UART 接收中断的回显噪声插入字段之间。 */
static inline uint32 lab_buf_puts(char *buf, uint32 pos, const char *s)
{
    while (*s)
        buf[pos++] = *s++;
    return pos;
}

static inline uint32 lab_buf_puti(char *buf, uint32 pos, int64 v)
{
    char tmp[24];
    int n = 0;
    uint64 u;

    if (v < 0) {
        buf[pos++] = '-';
        u = (uint64)(-v);
    } else {
        u = (uint64)v;
    }
    if (u == 0)
        tmp[n++] = '0';
    while (u > 0) {
        tmp[n++] = (char)('0' + (u % 10));
        u /= 10;
    }
    while (n > 0)
        buf[pos++] = tmp[--n];
    return pos;
}

#endif
