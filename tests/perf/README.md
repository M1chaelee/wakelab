# 性能回归固定样本

逐字节取自迁移前提交 `e3e87e9` 的 `docs/evidence/2026-12-07-repair/perf/`，保留同名文件；该目录已不在当前文件树。以该批 environment.json 记录的构建提交 51a01e87c1c2108db05a4fbc2618681bdf867cd7 为准。
B1 (10)、W1 (0) 各有 solo 和 pair 两组，每组五次独立启动。
SHA256SUMS 固定原始串口和环境。check_perf.py 验证历史表格和正文，
再在临时目录改写 tick 和破坏样本，检查重新统计和拒绝异常批次。
