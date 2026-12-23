/* 课程框架来源：OSLab 2026（GPL v2，按同路径对照） a5b97aa
 * 基于本队 Lab 9（dbdd8bc）。WakeLab 修改：为实验接口分配 23–34 号调用。 */
#pragma once
#include "../arch/type.h"

/* 系统调用号 (lab9 最终编号) */

#define SYS_brk 1               // 调整堆边界
#define SYS_mmap 2              // 创建内存映射
#define SYS_munmap 3            // 解除内存映射
#define SYS_fork 4              // 进程复制
#define SYS_wait 5              // 等待子进程退出
#define SYS_exit 6              // 进程退出
#define SYS_sleep 7             // 进程睡眠一段时间
#define SYS_getpid 8            // 获取当前进程的ID
#define SYS_exec 9              // 执行ELF文件
#define SYS_open 10             // 打开文件
#define SYS_close 11            // 关闭文件
#define SYS_read 12             // 读取文件
#define SYS_write 13            // 写入文件
#define SYS_lseek 14            // 移动读写指针
#define SYS_dup 15              // 复制文件权限
#define SYS_fstat 16            // 获取文件状态信息
#define SYS_get_dentries 17     // 获取目录下所有有效目录项
#define SYS_mkdir 18            // 创建目录文件
#define SYS_chdir 19            // 切换工作目录
#define SYS_print_cwd 20        // 打印工作目录的绝对路径
#define SYS_link 21             // 建立硬链接
#define SYS_unlink 22           // 解除硬链接

#define SYS_lab_produce 23      // 生产一个值；满返回 -1
#define SYS_lab_consume 24      // 消费一个值；返回数据或 -1
#define SYS_lab_status 25       // 拷贝通道状态快照到用户态
#define SYS_lab_trace_freeze 26 // 冻结事件缓冲区
#define SYS_lab_trace_export 27 // 经串口导出事件记录
#define SYS_lab_checkpoint 28   // 记录一个检查点事件
#define SYS_lab_check_queue 29  // 队列结构检查
#define SYS_lab_ticks 30        // 返回系统时钟 tick
#define SYS_lab_variant 31      // 返回版本变体编号
#define SYS_lab_trace_enable 32 // 开/关事件记录
#define SYS_lab_yield 34        // 主动让出 CPU，构造背景负载
#define SYS_lab_generation 33   // 返回当前进程槽位代次
#define SYS_MAX_NUM 34

/* 可以传入的最大字符串长度 */
#define STR_MAXLEN 127
