# P2P Core 文档索引

先读[实现状态与交接](IMPLEMENTATION_STATUS.md)，再按任务查设计。判断某个 API 是否可用，请查[当前公共头](../include/p2p.h)，不要从架构附录或预留目录推断。

## 构建、验证与测量

- [项目入口](../README.md) · [档位、裁剪与安装](build_profiles.md) · [本地验收与 CI 配置](acceptance.md)。本机验收矩阵 **8/8 通过**。已核实远端 CI：[S4 b37f606 · 52902166537](https://github.com/qlzqhhh/p2p-core/actions/runs/52902166537)、[P1-A eeda121 · 52904181433](https://github.com/qlzqhhh/p2p-core/actions/runs/52904181433)、[Tiny 预算与微基准 bcb1c77 · 52918409176](https://github.com/qlzqhhh/p2p-core/actions/runs/52918409176) 均成功。
- [S4/P0 对称帧、多 Peer 与迁移](process_loopback.md)：库内端点和 Peer 表供测试节点复用，仅本机回环；[S4.4 双机前置条件](acceptance.md)尚未满足。
- [Packet Pool 实测](packet_pool_benchmark.md)：05b 保留扫描，另提供按 DATA/CONTROL 分离的 FIFO；比较不同占用率下的获取和归还成本。
- [分层实测](layer_benchmark.md)：本机回环 B0–B5，启用 path 时追加 B6 发送准入。与[计划回环](../tests/plan_loopback.c)、[内存 RDV](../tests/rdv_loopback.c) 一样，不能据此宣称完成端到端 SDK。
- [S4 本机请求回显](process_benchmark.md)：B7 同进程双节点与 B8 双进程的请求对/秒、RTT 和调度实测。
- [持续窗口](window_benchmark.md)：单线程、共享请求 socket、1–8 个 Peer，按完成对数检查公平性并采样 p50/p99；[P1 三轮补测](p1d_multi_peer_load.md)记录窗口 1/16 的实测结果和边界。
- [P1 内部发送预算与多 Peer 负载](p1d_multi_peer_load.md)：非零每代额度事务、独立耗尽/补充验证，以及 loopback 窗口 RTT、吞吐和公平性测量；不替代双机验收。
- [P2 安全会话前置决策](security_readiness.md)：记录身份信任、Profile、协商、密钥生命周期、资源限制和验证证据的实现门槛；不代表已有安全功能或互通验证。
- [Tiny 内存与 Peer/计划微基准](p1_data_benchmark.md)：固定预算实测及组合路径 ns/op；不外推端到端性能。Linux Tiny 启动固定堆 10416 B，Standard 34648 B，完整说明见实现状态及档位文档。
- [布局断言](../tests/packet_layout.c) · [前端检查脚本](../tests/verify.sh) · [历史输出](../tests/results.txt)。11 个目标只验证前端，不等于目标机链接、运行或网络互通。

## 设计与实现的分界

| 设计资料 | 当前对应范围 |
|---|---|
| [架构 v1.3](ARCHITECTURE.md) | 第 1、2 节给出约束，第 3 节划分职责；附录是设计快照。已有 Engine、[会话模型](../internal/session_model.h)和[内部事件适配器](session_integration.md)，双路径收发仍是测试夹具，没有完整 SDK 或四角色服务。 |
| [Packet 合同](packet_contract_v1.md) | View 只描述访问区间，Ref 是 8 字节池内引用；固定池和租约已实现。异步持有、完整快速路径和高级 SDK 缓冲接口不能由此推出。 |
| [I/O 合同](io_contract_v1.md) | 现有 POSIX 非阻塞 UDP 和 poll 就绪后端；Completion、IOCP、APC 与宿主驱动仍是设计边界。 |
| [Web 边界](web_boundary_v1.md) | WebAssembly、浏览器 Transport 和宿主事件需独立设计与构建，尚无浏览器实现。 |

优先评估建连后的有效吞吐、PPS、CPU、内存、延迟、丢包与复制成本。不要用连接速度替代持续传输结果，也不要将单机回环外推到实际网络。
