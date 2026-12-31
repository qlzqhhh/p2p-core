# 实现状态与交接（至 P1 内部发送预算及多 Peer 负载）

**本机验证已完成，S4.4 双机未测。** S1 把会话状态接入 Engine；S2/S3 是同进程双路径夹具；S4 另建对称测试帧，两个子进程各自持有节点，在 IPv4 回环上双向收发。P1 将多 Peer 表和 UDP 回环端点移入静态库，迁移编排及帧仍由 tests 提供；内存 RDV 独立。不是完整 SDK。

原始备份：[标签 `backup/v0.1-original`](https://github.com/qlzqhhh/p2p-core/tree/backup/v0.1-original) 指向[提交 `2547b604aa23a1abd9d25c1e565c72f6d91915c9`](https://github.com/qlzqhhh/p2p-core/commit/2547b604aa23a1abd9d25c1e565c72f6d91915c9)。这是迭代前基线，不是本轮结果的提交号。设计依据为[架构 v1.3](ARCHITECTURE.md)，实际构建和调用以 [Makefile](../Makefile) 与 [include/p2p.h](../include/p2p.h) 为准。

## 下次接手先做什么

从源码根目录开始。先留存需要对比的 `work/` 报告，切换编译器、编译参数前清理。Linux 环境、工具要求及完整循环见[本地验收](acceptance.md)。

```sh
set -e
export CLANG=${CLANG:-clang}
gcc --version
"$CLANG" --version
make clean
make modules BUILD_PROFILE=standard
CC=gcc sh tests/acceptance.sh standard
```

1. Standard 下检查 `work/` 中 `phase08-loopback`、`phase13-session`、`phase14-plan`、`phase15-rdv`、`session-engine`、`dual-loopback`、`process-{frame,node,loopback}` 九组报告；按[模块依赖](build_profiles.md)核对 PASS/SKIP。
2. 核对 `work/results/phase12/udp_endpoint.txt` 及 `ar t work/build/libp2p-core.a`。关闭 codec 应保留端点与表，关闭 buffer 只保留两者中的表，关闭 data 两者均无。
3. 改动后复跑[八格验收](acceptance.md)，另做同机同参数的池、分层及进程基准；清理前保存日志。

## 哪些代码已经存在

| 范围 | 实际实现与证据 | 不包含 |
|---|---|---|
| 基础库 | [元数据](../core/metadata.c)、[Engine](../core/engine.c)、[poll 与事件](../core/engine_poll.c)、[POSIX UDP](../pal/socket/udp_posix.c)、[poll 就绪等待](../pal/poller/reactor_poll.c)、[定时器](../net/timer.c) | 自动创建业务连接、后台线程、跨线程唤醒、异步完成后端 |
| Packet 与 05b | [View](../buffer/packet_view_internal.h)、[Ref、租约与池](../buffer/packet_ref_internal.h)、[实现](../buffer/packet_ref.c)。保留首空槽扫描，显式选用索引后 DATA/CONTROL 两个 FIFO 独立，初始化 O(N)，获取和归还 O(1) | 不是全局默认切换；无并发池、异步请求池或公开零复制接口 |
| 08 受控双节点 | [夹具](../tests/loopback_fixture.c)接入两个 Engine 和本机 IPv4 UDP 端点；[测试](../tests/engine_loopback.c)覆盖截断、来源过滤、空包、池耗尽、背压与清理 | 夹具持有 socket，来源地址过滤不是身份认证；不是跨机 SDK |
| 13 Session/Path | [内部声明](../internal/session_model.h)、[模型](../path/session_model.c)、[单测](../tests/session_model.c)。单所有者、一次清零，Standard/Full 的 8 个会话共享 16 个路径槽，Tiny 启用时为 2/4；显式允许且模拟验证通过才可加入已检查路径。拒绝后仍待定，可关闭取消 | 单独使用模型时同步返回事件类型，由 S1 适配器负责投递；不做实际探测、自动择路或恢复超时 |
| 14 Active Data Plan | [测试适配器](../tests/plan_fixture.h)在活动路径选定后绑定计划；[回环测试](../tests/plan_loopback.c)验证发送准入，B6 测其逐包开销 | 仅 TX，未做 RX 会话匹配；逻辑直连切中转仍使用同一对 socket，不是实际转发 |
| 15 内存 RDV | [仅测试代码](../tests/rdv_loopback.c)：每次尝试只允许两个指定对象，各发布一次从本地 socket 读取的回环候选；双方发布后交换并用 UDP 回显。注入时间验证未就绪、拒绝、重复、超时与迟到 | RDV 本身没有发网络包，不依赖 13/14；没有服务端、登记协议、凭据验证或 NAT 穿透 |

### 验收 2：库与夹具的边界

| 阶段 | 已实现与验证 | 边界 |
|---|---|---|
| S1 · 库内 | [适配器](../path/session_engine.c)由调用方提供固定存储，绑定单个 RUNNING Engine。选路、恢复、关闭先发布事件再提交模型；队满返回 AGAIN，状态、代数和输出不变。[单测](../tests/session_engine.c)覆盖重试、取消、停止与销毁 | 不增加公开 API。停止清槽并解绑，保留标识计数器，不逐个补 CLOSED；授权仍是本地模拟。见[提交合同](session_integration.md) |
| S2 · 仅测试 | [双路径夹具](../tests/dual_fixture.h)持有两组独立回环 socket，Engine 借用本地端。切换保持 sid、更新代数和 watch token；迟到失败不破坏新路径。注入测试时钟验证失效后恢复或到期关闭 | DIRECT/RELAYED 是标签，没有中转服务器、网络探测或自动恢复策略 |
| S3 · 仅测试 | [实现](../tests/dual_fixture.c)在 TX 核对活动路径、代数和许可端点，计划准入后扣尝试预算；RX 在读包前检查普通事件位和 DATA 槽，不足则 AGAIN，匹配后复制发布带本地 sid/path 的 DATA。[测试](../tests/dual_loopback.c)覆盖背压、旧代、错误来源、截断、换路和关闭 | 此夹具独立于 P1 端点。队满重试不保证 UDP 无丢包；不是多会话路由或身份认证 |

**S3 是非对称测试帧。** Engine → 模拟对端只发裸载荷；模拟对端 → Engine 额外前置 16 字节（本机序的两个 `uint64_t`：接收侧 sid、选路代数），有效载荷 0–1200 字节。标签用于区分切回同端点后的旧包，不提供防重放或跨机线格式。双方没有协商这些值。

**模型生存期。** 句柄仅在本模型内有效。保存选择返回的新代数，迟到失败按代数核对。要保持活动路径，应先显式切换再删除旧路径；直接失去活动路径会进入恢复，等待显式选择或关闭。关闭立即回收该会话的槽，标识不在关闭时重置。这只适用于无异步在途引用的模型。

**计划计费。** 每会话槽一个固定记录，不逐包搜索。快照借用地址不变且存活的模型，同一代的载荷上限和尝试预算各为 1–65535，夹具限制载荷至 1200 字节。副本共享余额，重复绑定不补充。超限返回 `P2P_TOO_LARGE` 且不扣；准入一次扣一次，含空包和随后池或 socket 失败。耗尽返回 `P2P_AGAIN`，所有者显式重置而非累加。换路、活动路径失效或删除、关闭后旧快照不可准入或补充，切回和复用槽也不例外。这不是拥塞控制。

## 资源与 ABI：设计合同和现状的差异

- **公开符号。** [架构附录 A](ARCHITECTURE.md) 列 26 个基础函数；当前公共头只声明并实现 9 个：`p2p_abi_version`、`p2p_strerror`、`p2p_create`、`p2p_state`、`p2p_start`、`p2p_stop`、`p2p_poll`、`p2p_next_event_v1`、`p2p_destroy`。没有 `create_in`、能力查询、配置/绑定、唤醒、网络变更、会话控制、发送、路径查询或统计接口。枚举、结构和静态库中的内部符号不代表公开功能。
- **版本。** 创建传编译期 `P2P_ABI_V1`（`0x00010000`）；[校验](../internal/abi.h)要求主版本非零且相同，库次版本不低于调用者要求。[测试](../tests/metadata.c)覆盖错误码和版本规则。该值不保证附录全部可用，更不是 RDV、Relay、Wire 或安全协议版本。未完成完整导出、跨版本二进制或协议互通验证。
**Tiny 编译期预算。** [统一容量](build_profiles.md#固定容量)在 Linux x86_64 上使 Tiny Engine 降至 10296 字节，启动固定堆 10416 字节；Standard/Full 保持 34264/34648 字节。相对原有统一容量的 Standard 预算，Tiny 启动固定堆少 24232 字节（约 69.9%），不含分配器开销、调用方 Packet Pool slab 或完整应用节点的全部存储。Arena 评估见下文，目前不实施。

- **Engine。** [创建](../core/engine_resources.c)用一次固定大小的 `calloc`，销毁时一次 `free`；启动时等待后端另为 waitset 及其固定表分配存储，不是全程一次分配或无堆。按档位容量，Tiny 事件 FIFO 为 8 × 1200 字节，Standard/Full 为 16 × 2048 字节，均为 STOPPED 留一项。每轮最多处理 1 个到期任务及对应档位监听槽数的就绪通知。无等待依赖时合法 poll 返回 `P2P_UNSUPPORTED`。
- **Packet。** [合同](packet_contract_v1.md)中的 View 在 32/64 位通常为 12/16 字节，Ref 固定 8 字节；均非公开 ABI 或线格式。池由调用方提供 slab、代数和占用表并串行使用；索引模式还需独立 `uint16_t` 数组，每槽 2 字节，不足则失败。05b 本机内部池结构从 40 增至 56 字节，两种模式都需重编。租约须在池重置或代数回绕前归还；不要把池内 token 当全局句柄。[回环夹具](../tests/loopback_fixture.h)每端 Tiny 1 DATA、Standard/Full 2 DATA，另留 1 CONTROL、步长 1232；这些和模型容量都不是各档位的产品内存承诺。

## 已测到哪里

- [验收脚本](../tests/acceptance.sh)：Linux，GCC、Clang × tiny、standard、full、trimmed。本机验收矩阵 **8/8 通过**。已核实的远端 CI：[S4 b37f606 · 52902166537](https://github.com/qlzqhhh/p2p-core/actions/runs/52902166537)、[P1-A eeda121 · 52904181433](https://github.com/qlzqhhh/p2p-core/actions/runs/52904181433) 均成功，不代表后续端点改动已通过远端 CI。CI 不包含基准和双机测试。
- P1 本机附加检查：两编译器分别连续切换 Standard 归档，核对 `peer_table.o` 和 `udp_endpoint.o` 的保留、裁剪与恢复；测试帧与节点均不入库。GCC Standard `make check` 通过 ASan + UBSan（启用泄漏检测）。这些附加检查不属于远端矩阵。
- [P1 同条件复测](process_benchmark.md)：同核单在途，前后各 18 轮核验 18 万对。1200 B 时 B7 从 251450 降至 246625 对/秒，B8 从 137651 升至 143516 对/秒；两者 p99 均升高。B7 非自愿切换增多，不能据此认定改动的净成本。[窗口复测](window_benchmark.md) 16 组完成 2,072,678 对，峰值最高 128，无超时；不代表双机或慢 Peer 表现。
- P1 Tiny 预算后重跑本机完整验收：GCC 11.4、Clang 15 × tiny/standard/full/trimmed 共 **8/8**；Tiny/Standard/Full 内存报告复测。GCC Standard ASan/UBSan/leak 验收及 11 项目标布局通过。远端提交 [`bcb1c77`](https://github.com/qlzqhhh/p2p-core/commit/bcb1c77efea9ceceb57c99ca1acea2cbd33a8b91) 的 Actions [52918409176](https://github.com/qlzqhhh/p2p-core/actions/runs/52918409176) 八格全通过。
- **P1-D 内部每代发送预算**：`peer_route` 显式接收非零 `max_attempts`，在路由/计划事务提交中绑定到新代；默认 process-node 传 `UINT16_MAX`。Standard 边界测试覆盖两个 Peer 的额度隔离、耗尽、显式补充、零值拒绝、失败换路和移除不改状态，以及换代后旧计划失效；GCC ASan/UBSan 通过。该参数仅属内部接口，公开 ABI 未改。
- [多 Peer 持续窗口补测](p1d_multi_peer_load.md)：CPU 7、GCC `-O2`、1/2/4/8 Peer、64/1200 B、窗口 1/16，三轮各 500 ms；核验四方向实际计数、每 Peer 完成数和 p50/p99。公平指数约 1；窗口 16 未提高总吞吐并显著提高 RTT。仅是单机 loopback 组合负载，TX/RX/Event/lookup 未独立计时，也不替代 S4.4 双机测试。
- [Peer/计划组合微基准](p1_data_benchmark.md)：CPU 7、三轮、预热、1/2/4/8 Peer。Clang 15 中位数由 5.80 增至 6.71 ns/op，GCC 11 由 7.90 增至 8.63 ns/op。只代表 `peer_find + model_plan_refill + model_plan_take` 组合，不单独证明任何子步骤耗时，也不解释窗口吞吐变化。
- **Arena 评估：暂缓。** Engine 当前为一次固定对象分配，等待后端只在启动阶段再分配资源，稳态没有逐包堆分配；Packet Pool slab 已由调用者提供。caller-owned Arena 不会缩减 Engine 内嵌数组，还需处理对齐、容量、创建回滚和兼容。当前未证明 Arena 可减少总存储或简化所有权；若 MCU 明确禁止 `calloc`，再评估独立的 `p2p_create_in(storage, bytes, out)`，目前不宣称无堆或 MCU 支持。
- [11 个目标](../tests/verify.sh)仅以 `-ffreestanding -fsyntax-only` 检查 Packet 布局和元数据翻译单元，再比对[历史输出](../tests/results.txt)。不是 11 套库的编译链接、模拟器或实机收发。
- [05b 同次对照](packet_pool_benchmark.md)：Linux x86_64、GCC 11.4、`-O2`，99.9% DATA 占用时扫描/FIFO 中位数为 450.56/13.49 ns 每次获取归还；空池为 11.70/13.45 ns。只测连续占用前缀，不读写包体。
- 此前按[分层基准口径](layer_benchmark.md)重测：Linux x86_64、CPU 7、GCC 11.4、`-O2`，单线程 IPv4 回环、一个在途包，64–1200 字节，126 轮核验 378 万包。1200 字节时 B5/B6 接收中位数 544087/544710 PPS。两者范围重叠，不能推断提速。B6 仅比 B5 多 TX 计划检查与扣减，不计绑定、补充、S3 双路径 RX 或切换；不是饱和、跨机、安全会话或真实中转测量。

## P1 数据面归属

- [Peer 表](../data/peer_table.c)内嵌 session_engine，管理最多 8 个显式关联、来源、线端代数、活动计划、备用路径与收发计数。按关联线性查找，成功换路才替换记录。删除后末项填空，必须重查借用指针；新关联须超过全表退役代数高水位。
- [端点](../data/udp_endpoint.c)负责 IPv4 回环绑定与 watch 切换、计划准入、池租约归还、来源和活动路径核验及复制发布 DATA。同步编解码回调只借用本次缓冲。切 socket 不自动改路由，接收不建表，来源过滤不是认证。
- [测试节点](../tests/process_node.c)持有固定地址的表、池及活动和停放端点，决定切换和更新时机；先撤 watch 或销毁 waitset 再关闭。24 B 帧、FIFO 同槽元数据、端口交换、回显和进程监督不入库。无新增公开接口。

## S4/P0 验收范围

| 项目 | 已核对的证据 | 限制 |
|---|---|---|
| S4.1 | [编解码测试](../tests/process_frame_test.c)：双向相同的 24 B 网络序头，0–1200 B 载荷，共享关联和代数映射到不同本地标识 | 不兼容 S3 夹具；不是正式 Wire 或认证 |
| S4.2–3 | [进程监督与回显](../tests/process_loopback.c)：正常场景每端 16 次请求及回显；无响应、提前 EOF、停滞分别检查退出状态、回收及描述符数量 | 本机 fork、管道同步，不是异机故障检测 |
| P0 | [节点测试](../tests/process_node_test.c)：单 socket 多 Peer、独立预算、拒绝错投、背压和槽复用；[迁移](process_loopback.md)：双端 A → B → A，sid 稳定，拒绝提前 B、错误关联和旧代 A | 多 Peer 与迁移分场景验证，未测大规模并发或自动择路 |
| S4.4 | **未测**，缺少获授权的两台隔离网 Linux 主机；[前置条件及记录要求](acceptance.md) | CI、B8、同机不同端口均不能替代 |

## 后续优先级（按顺序，计划不算交付）

1. **P0 本机回归与 S4.4 条件补验**：保留上述帧、节点、进程、迁移、故障及裁剪断言；双机授权和独立运行入口具备后单列补验 S4.4。
2. **P2 安全会话生产前门槛**：先按[安全会话前置决策](security_readiness.md)明确身份信任、Profile/成熟实现、协商与密钥生命周期、失败关闭和互通证据；决策与授权未齐前不实现伪握手、不部署公网服务、不冻结 V1。
3. **P3 按需扩展**：IPv6、TCP、NAL、额外平台和高级缓冲接口分别立项；批量 I/O 与并行优化须有同配置测量依据。

**平台分开验收。** 先保留 Linux POSIX 回环基线。每个目标单列前端、目标编译链接、模拟器运行、实机验证四级证据，不跳级声明支持。

| 待做目标 | 前提与首个验收点 |
|---|---|
| Linux 其他架构、嵌入式 | 准备目标 sysroot 和 libc；分别验证 i686、ARM32/64、MIPS 大小端的对齐、时间、资源和实际 UDP 收发 |
| Android | NDK/Bionic 工具链和设备就绪后，先验证前后台、网络变化和回环清理 |
| macOS/BSD | 先取得原生构建运行环境，替换 GNU 链接器专用测试手段；先验 POSIX/poll，再评估 kqueue |
| Windows | 独立 Winsock 生命周期、错误映射和句柄测试；先实现 readiness，再另审 IOCP/APC 的取消、终态和销毁 |
| Web/WASM | 先确定[宿主 Transport 与网关边界](web_boundary_v1.md)，再测非阻塞推进、背压与关闭；不假定浏览器可直接使用原生 UDP |

另外立项：外部 arena 与资源查询、完整 SDK ABI 冻结、协议字节表与历史样本、STUN/穿透、IPv6 端到端与 TCP、设备接入、批量 I/O、[Completion 请求池](io_contract_v1.md)及高级缓冲 API。先明确兼容、所有权和资源预算，再按独立需求实现；未通过安全和互通门槛前不部署公网服务。
