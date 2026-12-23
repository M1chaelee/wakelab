/* 同一个生产者、容量 1 的数据通道和独立确认通道。序号原样返回。
 * 预热、退出哨兵、wait 和串口导出均不进入正式窗口。 */
#include "lab.h"

#define WARM 64
#define STOP 0x7fffffff

static void send(uint32 ch, uint32 value)
{
    lab_require(sys_lab_produce(ch, value) == 0, "perf produce");
}

static void consumer(uint32 ch)
{
    for (;;) {
        int64 value = sys_lab_consume(ch);
        if (value == STOP)
            sys_exit(0);
        lab_require(value >= 0, "perf consume");
        send(2, value);
    }
}

static void exchange(uint32 seq, uint32 channels, uint32 gap)
{
    for (volatile uint32 i = 0; i < gap; i++)
        asm volatile("nop");
    send(channels ? seq % channels : 0, seq);
    lab_require(sys_lab_consume(channels ? 2 : 0) == seq, "perf sequence");
}

static void report(const char *mode, uint32 rounds, uint64 ticks,
                   lab_status_view_t *a, lab_status_view_t *b,
                   uint32 waiters, uint32 active, uint32 queues, uint32 gap)
{
    char buf[512];
    uint32 n = lab_buf_puts(buf, 0, "PERF mode=");
    n = lab_buf_puts(buf, n, mode);
#define FIELD(key, val) do { n = lab_buf_puts(buf, n, " " #key "="); \
                             n = lab_buf_puti(buf, n, (val)); } while (0)
    FIELD(rounds, rounds);
    FIELD(ticks, ticks);
    FIELD(scanned, b->slot_scans - a->slot_scans);
    FIELD(visits, b->waiter_visits - a->waiter_visits);
    FIELD(notifies, b->wakes - a->wakes);
    FIELD(ready, b->wake_ready - a->wake_ready);
    FIELD(variant, b->variant);
    FIELD(warm, WARM);
    FIELD(waiters, waiters);
    FIELD(active, active);
    FIELD(queues, queues);
    FIELD(gap, gap);
    FIELD(elapsed, b->now - a->now);
    FIELD(notify, b->notify_time - a->notify_time);
    FIELD(read1024, b->read_cost);
    FIELD(errors, b->clock_errors + (b->now <= a->now));
    FIELD(completed, b->consumed - a->consumed);
#undef FIELD
    n = lab_buf_puts(buf, n, "\n");
    sys_write(STDOUT, n, buf);
}

void main(int argc, char **argv)
{
    uint32 rounds = argc > 1 ? lab_parse_u32(argv[1]) : 0;
    if (!rounds)
        rounds = 200;
    const char *mode = argc > 2 && argv[2][0] ? argv[2] : "solo";
    uint32 channels = mode[0] == 's' ? 0 : mode[0] == 'd' ? 2 : 1;
    uint32 workers = mode[0] == 'm' ? 3 : mode[0] == 't' && mode[1] == 'w' ? 2 : channels;
    uint32 active = mode[0] == 'a' ? 2 : 0;
    uint32 gap = mode[0] == 'g' ? 10000 : 0;
    int trace = mode[0] == 't' && mode[1] == 'r';
    sys_lab_trace_enable(0);

    for (uint32 i = 0; i < workers; i++) {
        int pid = sys_fork();
        lab_require(pid >= 0, "perf fork");
        if (!pid)
            consumer(i % channels);
    }
    for (uint32 i = 0; i < active; i++) {
        int pid = sys_fork();
        lab_require(pid >= 0, "perf background");
        if (!pid) {
            // 只参与调度，不访问实验资源。运行至正式窗口结束以后。
            for (uint32 j = 0; j < 3 * (rounds + WARM); j++)
                lab_yield();
            sys_exit(0);
        }
    }
    for (uint32 i = 0; i < WARM; i++)
        exchange(i, channels, gap);
    lab_status_view_t a, b;
    uint32 waiters = 0;
    for (uint32 ch = 0; ch < channels; ch++) {
        lab_require(lab_wait_waiters(ch, workers / channels, 80) == 0, "perf warm waiters");
        lab_require(lab_view_status(ch, &a) == 0, "perf warm status");
        waiters += a.waiters;
    }
    uint32 ack = channels ? 2 : 0;
    if (trace)
        sys_lab_trace_enable(2);
    uint64 t0 = sys_lab_ticks();
    lab_require(lab_view_status(ack, &a) == 0, "perf start");
    for (uint32 i = 0; i < rounds; i++)
        exchange(i + WARM, channels, gap);
    lab_require(lab_view_status(ack, &b) == 0, "perf end");
    uint64 ticks = sys_lab_ticks() - t0;
    if (trace)
        sys_lab_trace_freeze();

    for (uint32 i = 0; i < workers; i++) {
        send(i % channels, STOP);
        uint32 status = 0;
        lab_require((int)syscall(SYS_wait, &status) > 0 && status == 0, "perf reap");
    }
    for (uint32 i = 0; i < active; i++) {
        uint32 status = 0;
        lab_require((int)syscall(SYS_wait, &status) > 0 && status == 0, "perf background reap");
    }
    report(mode, rounds, ticks, &a, &b, waiters, active, channels + 1, gap);
    if (trace)
        sys_lab_trace_export();
    sys_exit(0);
}
