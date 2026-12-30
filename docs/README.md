# P2P Core 架构设计 V1.3

本目录是 V1.3 架构评审稿，重点冻结**数据面边界和生命周期合同**，不是已完成的通信实现。

## 重点结论

1. 第一优先级是连接建立后的持续传输效率：有效吞吐、PPS、CPU、内存、低延迟、丢包和复制成本共同评估。
2. `p2p_packet_view_v1` 是处理视图：32 位通常 12 字节，64 位通常 16 字节；指针导致的差异是预期，不是版本漂移。
3. `p2p_packet_ref_v1` 是固定池队列引用：32/64 位都为 8 字节；队列不携带平台结构和大段上下文。
4. 基础 Packet 不放所有权、重传、日志、Socket、Session、`OVERLAPPED` 或回调指针；新元数据使用 sidecar、lease 或 request。
5. PAL 现在预留三类执行后端：Readiness（epoll/poll/kqueue/WSAPoll）、Completion（IOCP/APC/io_uring）和 Host-driven（Web/GUI/游戏宿主）。
6. IOCP、APC、Web 的**架构边界已经确定**，具体函数签名、浏览器协议和优化实现尚未冻结。
7. 这三类后端不会让 Tiny 数据路径承担其开销：Tiny 使用同步 readiness 路径；完成后端才启用有界 I/O Request Pool；Web 是独立构建目标。

## 文件

- `ARCHITECTURE.md`：人类和 AI 应优先阅读的总文档。
- `packet_contract_v1.md`：Packet、Storage、Pool、所有权、Fast Path 和低延迟合同。
- `io_contract_v1.md`：PAL 三类执行后端、同步/异步完成语义。
- `web_boundary_v1.md`：WebAssembly、浏览器 Transport 和宿主事件边界。
- `packet_layout.c`、`verify.sh`、`results.txt`：11 个目标的 C99 布局检查。

## 状态标记

- **已确定的架构边界**：优先级、Packet 不变量、所有权终态、三类 I/O 后端边界、Transport 不强制拥有 `pal_socket`。
- **初步建议**：字段的最终名字、池 class 数量、批量 API 参数、Completion API 参数、Web 网关协议。
- **尚未实现**：本目录没有声称 IOCP、APC、Web、Packet Pool 或 Fast Path 已经实现。

## 验证结果

`results.txt` 是前端布局检查结果。它验证 C99 结构体字段顺序、预期大小和关键偏移，不等于真实平台的链接、运行、网络互通或性能测试。
