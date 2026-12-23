/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 沿用本队 Lab 9（dbdd8bc） 中的课程实现。 */
#include "mod.h"

// 从begin开始对连续n个字节赋值data
void memset(void *begin, uint8 data, uint32 n)
{
    uint8 *d = (uint8 *)begin;
    uint64 pattern = (uint64)data;

    pattern |= pattern << 8;
    pattern |= pattern << 16;
    pattern |= pattern << 32;

    while (n > 0 && ((uint64)d & 7) != 0)
    {
        *d++ = data;
        n--;
    }

    uint64 *dw = (uint64 *)d;
    while (n >= 8)
    {
        *dw++ = pattern;
        n -= 8;
    }

    d = (uint8 *)dw;
    while (n > 0)
    {
        *d++ = data;
        n--;
    }
}

// 从src向dst拷贝n个字节的数据
void memmove(void *dst, const void *src, uint32 n)
{
    uint8 *d = (uint8 *)dst;
    const uint8 *s = (const uint8 *)src;

    if (d == s || n == 0)
        return;

    if ((uint64)d < (uint64)s)
    {
        while (n > 0 && (((uint64)d | (uint64)s) & 7) != 0)
        {
            *d++ = *s++;
            n--;
        }

        uint64 *dw = (uint64 *)d;
        const uint64 *sw = (const uint64 *)s;
        while (n >= 8)
        {
            *dw++ = *sw++;
            n -= 8;
        }

        d = (uint8 *)dw;
        s = (const uint8 *)sw;
        while (n > 0)
        {
            *d++ = *s++;
            n--;
        }
    }
    else
    {
        d += n;
        s += n;
        while (n > 0)
        {
            *--d = *--s;
            n--;
        }
    }
}

// 字符串p的前n个字符与q做比较
// 按照ASCII码大小逐个比较
// 相同返回0 大于或小于返回正数或负数
int strncmp(const char *p, const char *q, uint32 n)
{
    while (n > 0 && *p && *p == *q)
        n--, p++, q++;
    if (n == 0)
        return 0;
    return (uint8)*p - (uint8)*q;
}

// 返回字符串长度
int strlen(const char *str)
{
    int i = 0;
    while (str[i] != '\0')
        i++;
    return i;
}