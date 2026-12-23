#pragma once
#include "../arch/type.h"
#include "../lock/type.h"
#include "../proc/type.h"

/* WakeLab W1/M1: 实验资源、事件追踪与统计 */

/* 首版最多 3 个静态实验队列，一次启动期间不销毁 */
#define LAB_CHANNEL_COUNT 3

/* 追踪缓冲区容量；写满后只增加 dropped 计数，不静默覆盖 */
#define LAB_TRACE_CAPACITY 4096

#ifndef LAB_M1_VARIANT
#define LAB_M1_VARIANT 0        /* 0: 修正版；1: 过期判断；2: 唤醒后不复查；10: B1 扫描对照 */
#endif

#ifndef LAB_B1_WAKEUP
#define LAB_B1_WAKEUP 0         /* 1: 用 B1 的全进程表扫描唤醒做对照 */
#endif

/* 事件类型（与 docs/DESIGN.md 保持一致） */
#define LAB_VARIANT (LAB_B1_WAKEUP ? 10 : LAB_M1_VARIANT)

enum lab_event
{
    LAB_EV_CONDITION_CHECK = 1,
    LAB_EV_WAIT_ENQUEUE    = 2,
    LAB_EV_SLEEP           = 3,
    LAB_EV_PRODUCE         = 4,
    LAB_EV_WAKE_ATTEMPT    = 5,
    LAB_EV_WAKE_READY      = 6,
    LAB_EV_DISPATCH        = 7,
    LAB_EV_CONSUME         = 8,
    LAB_EV_EXIT            = 9,
    LAB_EV_CHECKPOINT      = 10,
    LAB_EV_ASSERT_FAIL     = 11,
};

#define LAB_TRACE_FLAG_TIME_VALID (1u << 0)

/* 事件记录：48 字节。内存布局按 C 对齐；串口输出把 time 放在最后，解析按字段名。 */
typedef struct lab_trace_record
{
    uint64 seq;        // 单调事件序号
    uint64 time;       // 客体 CLINT mtime
    uint32 pid;        // 事件关联的进程：WAKE_READY/DISPATCH 为目标，其余为当前进程
    uint32 generation; // 进程槽位代次
    uint16 queue_id;   // 实验资源编号
    uint16 event;      // enum lab_event
    uint8  state;      // 事件发生时的进程状态
    uint8  cpu;        // CPU 编号
    uint16 flags;      // LAB_TRACE_FLAG_*
    uint64 arg0;       // 事件专用参数 0
    uint64 arg1;       // 事件专用参数 1
} lab_trace_record_t;

typedef char lab_trace_record_size_check[(sizeof(lab_trace_record_t) == 48) ? 1 : -1];

/* 实验资源：容量为 1 的共享缓冲区 */
typedef struct lab_channel
{
    spinlock_t cond_lock; // 条件锁：保护 count/value 与本通道的等待队列操作
    waitq_t *q;           // 对应的静态等待队列
    uint64 value;         // 缓冲区数据
    uint64 produced;      // 累计生产次数
    uint64 consumed;      // 累计消费次数
    uint32 count;         // 当前缓冲区数据量（0 或 1）
    uint32 id;            // 通道编号
} lab_channel_t;

/* 状态快照，经系统调用拷贝到用户态 */
typedef struct lab_status
{
    uint64 count;         // 本通道当前数据量
    uint64 produced;      // 本通道累计生产
    uint64 consumed;      // 本通道累计消费
    uint64 waiters;       // 本通道当前等待者数量
    uint64 wakes;         // 所有通道累计的唤醒操作次数
    uint64 wake_ready;    // 所有通道累计、被置为 RUNNABLE 的等待者人次（验证 wake_all）
    uint64 waiter_visits; // 所有通道累计：W1 唤醒时访问的等待节点数
    uint64 slot_scans;    // 所有通道累计：B1 唤醒时扫描的进程槽数
    uint64 variant;       // LAB_VARIANT：0/1/2 或 10（B1）
    uint64 queue_ok;      // 队列结构检查结果（0 通过）
    uint64 trace_count;   // 已记录事件数
    uint64 now;
    uint64 notify_time;
    uint64 read_cost;
    uint64 clock_errors;
    uint64 slot;
    uint64 trace_dropped; // 因缓冲区满丢弃的事件数
} lab_status_t;

/* 17 个 uint64 = 136 字节；与用户态 lab_status_view_t 必须保持同序同宽 */
typedef char lab_status_size_check[(sizeof(lab_status_t) == 136) ? 1 : -1];
