/* 已持有 wait_lock，基础链表校验通过。只读。正常返回 0，异常返回 -1。 */
static int lesson_audit(const waitq_t *q)
{
    /* TODO 3A：检查等待方式混用和重复进程身份。 */
    return 0;
}
