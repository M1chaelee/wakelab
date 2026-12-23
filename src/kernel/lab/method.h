#pragma once
#include "type.h"

/* channel.c: 实验资源与统计 */

void lab_init(void);                                  // 初始化实验通道与追踪
int lab_produce(uint32 ch, uint64 value);             // 0 成功；-1 通道非法或已满
int lab_consume(uint32 ch, uint64 *value);            // 0 成功；-1 通道非法
int lab_status(uint32 ch, lab_status_t *out);         // 0 成功；-1 通道非法
int lab_check_queue(uint32 ch);                       // 0 结构正常；-1 异常
lab_channel_t *lab_channel_get(uint32 ch);            // 越界返回 NULL

/* trace.c: 事件追踪 */

uint64 lab_time(void);
void trace_init(void);                                // 复位缓冲区（仅启动期调用）
void trace_record(uint16 event, uint16 qid, uint32 pid,
                  uint32 gen, uint8 state, uint64 a0, uint64 a1);
void trace_here(uint16 event, uint16 qid, uint64 a0, uint64 a1);
void trace_freeze(void);                              // 冻结后不再写入
int trace_export(void);                               // 串口导出自上次冻结的快照
int trace_set_enabled(int on);                        // 返回先前状态；冻结后返回 -1 且不改记录
uint32 trace_count(void);
uint32 trace_dropped(void);

/* 统计：单核下在锁内递增，进程上下文中读取 */
void lab_stat_waiter_visited(uint32 n);
void lab_stat_slot_scanned(uint32 n);
void lab_stat_wake_ready(uint32 n);
