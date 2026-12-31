# P1 数据面微基准

本页记录 Peer 查找与发送计划组合路径的 CPU 微基准。它不代表 UDP 网络吞吐，不能单独解释端到端回显或窗口基准的变化。

## Peer 查找与计划准入

Linux x86_64，CPU 7 固定，Clang 15 和 GCC 11 分别以 `-O2` 构建。每个配置预热 200,000 次，再测三轮各 2,000,000 次。Peer 数据以真实 Session Model API 初始化，计时内按 association 轮转；每次操作运行 `peer_find`、`model_plan_refill` 和 `model_plan_take`，并检查返回码。计时内还有关联值的本地累加，轮末才写 volatile sink。

| 编译器 | Peer | 三轮 ns/op | 中位数 |
|---|---:|---|---:|
| Clang 15 | 1 | 5.80 / 5.79 / 5.80 | 5.80 |
| Clang 15 | 2 | 5.91 / 5.90 / 5.89 | 5.90 |
| Clang 15 | 4 | 6.11 / 6.12 / 6.14 | 6.12 |
| Clang 15 | 8 | 6.71 / 6.71 / 6.71 | 6.71 |
| GCC 11 | 1 | 7.90 / 7.90 / 7.88 | 7.90 |
| GCC 11 | 2 | 8.00 / 7.97 / 7.99 | 7.99 |
| GCC 11 | 4 | 8.19 / 8.19 / 8.19 | 8.19 |
| GCC 11 | 8 | 8.63 / 8.65 / 8.63 | 8.63 |

在已测 1–8 Peer 范围内，组合路径随 Peer 数增加不到 1 ns/op。当前容量只有 8，数据不支持仅因这个结果引入哈希结构。查找与计划函数未被单独计时；该基准不能解释 W=16 的端到端吞吐下降、B7 前后差异或系统调度开销。

基准使用单独 `make BUILD_PROFILE=standard bench-lookup`，不加入 `check` 或 CI 日常验收；Tiny 因 Peer 模块未启用而 SKIP。复现时可用 `taskset -c 7 make CC=/opt/rocm/llvm/bin/clang BUILD_PROFILE=standard bench-lookup`。本机原始输出保存在 stage4 的 `p1c/lookup-*.log`，构建生成物位于 `work/lookup-bench/`，不会提交。
