# 实现状态与交接（至 15）

**当前交付是可裁剪的 C99 静态库和本地验证程序，不是完整 P2P SDK。** 已能分别验证 Engine 回环、会话与路径状态、发送准入、内存候选交换。它们尚未连成一个拥有真实对端身份、接收路由和网络协调协议的会话。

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

1. 先看 `work/phase08-loopback/test.txt`、`work/phase13-session/test.txt`、`work/phase14-plan/test.txt`、`work/phase15-rdv/test.txt`，Standard 下四者都应 PASS。若不符，先检查[模块依赖](build_profiles.md)，不要把预期外 SKIP 计为通过。
2. **优先做下表 S1：把会话状态变化接到 Engine 的有界事件队列。** 先补队列满时的失败测试，再决定提交状态和发布事件的次序。不要同时扩展公共 ABI、线格式或网络服务。
3. 改动后复跑[完整 8 格矩阵](acceptance.md)；改数据面时再单独执行 `make bench-packet-pool`、`make BUILD_PROFILE=standard bench-layers`，记录编译参数、核绑定、负载和同次对照。下一次 `make clean` 前保存日志。

## 哪些代码已经存在

| 范围 | 实际实现与证据 | 不包含 |
|---|---|---|
| 基础库 | [元数据](../core/metadata.c)、[Engine](../core/engine.c)、[poll 与事件](../core/engine_poll.c)、[POSIX UDP](../pal/socket/udp_posix.c)、[poll 就绪等待](../pal/poller/reactor_poll.c)、[定时器](../net/timer.c) | 自动创建业务连接、后台线程、跨线程唤醒、异步完成后端 |
| Packet 与 05b | [View](../buffer/packet_view_internal.h)、[Ref、租约与池](../buffer/packet_ref_internal.h)、[实现](../buffer/packet_ref.c)。保留首空槽扫描，显式选用索引后 DATA/CONTROL 两个 FIFO 独立，初始化 O(N)，获取和归还 O(1) | 不是全局默认切换；无并发池、异步请求池或公开零复制接口 |
| 08 受控双节点 | [夹具](../tests/loopback_fixture.c)接入两个 Engine 和本机 IPv4 UDP 端点；[测试](../tests/engine_loopback.c)覆盖截断、来源过滤、空包、池耗尽、背压与清理 | 夹具持有 socket，来源地址过滤不是身份认证；不是跨机 SDK |
| 13 Session/Path | [内部声明](../internal/session_model.h)、[模型](../path/session_model.c)、[单测](../tests/session_model.c)。单所有者、一次清零，8 个会话共享 16 个路径槽；显式允许且模拟验证通过才可加入已检查路径。拒绝后仍待定，可关闭取消 | 同步返回事件类型，不向 Engine 投递；不做实际探测、自动择路或恢复超时 |
| 14 Active Data Plan | [测试适配器](../tests/plan_fixture.h)在活动路径选定后绑定计划；[回环测试](../tests/plan_loopback.c)验证发送准入，B6 测其逐包开销 | 仅 TX，未做 RX 会话匹配；逻辑直连切中转仍使用同一对 socket，不是实际转发 |
| 15 内存 RDV | [仅测试代码](../tests/rdv_loopback.c)：每次尝试只允许两个指定对象，各发布一次从本地 socket 读取的回环候选；双方发布后交换并用 UDP 回显。注入时间验证未就绪、拒绝、重复、超时与迟到 | RDV 本身没有发网络包，不依赖 13/14；没有服务端、登记协议、凭据验证或 NAT 穿透 |

**模型生存期。** 句柄仅在本模型内有效。保存选择返回的新代数，迟到失败按代数核对。要保持活动路径，应先显式切换再删除旧路径；直接失去活动路径会进入恢复，等待显式选择或关闭。关闭立即回收该会话的槽，标识不在关闭时重置。这只适用于无异步在途引用的模型。

**计划计费。** 每会话槽一个固定记录，不逐包搜索。快照借用地址不变且存活的模型，同一代的载荷上限和尝试预算各为 1–65535，夹具限制载荷至 1200 字节。副本共享余额，重复绑定不补充。超限返回 `P2P_TOO_LARGE` 且不扣；准入一次扣一次，含空包和随后池或 socket 失败。耗尽返回 `P2P_AGAIN`，所有者显式重置而非累加。换路、活动路径失效或删除、关闭后旧快照不可准入或补充，切回和复用槽也不例外。这不是拥塞控制。

## 资源与 ABI：设计合同和现状的差异

- **公开符号。** [架构附录 A](ARCHITECTURE.md) 列 26 个基础函数；当前公共头只声明并实现 9 个：`p2p_abi_version`、`p2p_strerror`、`p2p_create`、`p2p_state`、`p2p_start`、`p2p_stop`、`p2p_poll`、`p2p_next_event_v1`、`p2p_destroy`。没有 `create_in`、能力查询、配置/绑定、唤醒、网络变更、会话控制、发送、路径查询或统计接口。枚举、结构和静态库中的内部符号不代表公开功能。
- **版本。** 创建传编译期 `P2P_ABI_V1`（`0x00010000`）；[校验](../internal/abi.h)要求主版本非零且相同，库次版本不低于调用者要求。[测试](../tests/metadata.c)覆盖错误码和版本规则。该值不保证附录全部可用，更不是 RDV、Relay、Wire 或安全协议版本。未完成完整导出、跨版本二进制或协议互通验证。
- **Engine。** [创建](../core/engine_resources.c)用一次固定大小的 `calloc`，不支持外部 arena；启动时首次推进还会为 waitset 和三张表另做四次分配，停止或销毁时释放。不能称为全程一次分配或无堆。按[内部常量](../internal/engine.h)，16 项复制 FIFO 每项最多 2048 字节，单载荷区即 32768 字节，另计头、状态和等待资源。普通发布最多占 15 项，为 STOPPED 留一项。16 个定时器槽，8 个监听槽；每轮最多处理 1 个到期任务及 8 个就绪通知。无等待依赖时合法 poll 返回 `P2P_UNSUPPORTED`。
- **Packet。** [合同](packet_contract_v1.md)中的 View 在 32/64 位通常为 12/16 字节，Ref 固定 8 字节；均非公开 ABI 或线格式。池由调用方提供 slab、代数和占用表并串行使用；索引模式还需独立 `uint16_t` 数组，每槽 2 字节，不足则失败。05b 本机内部池结构从 40 增至 56 字节，两种模式都需重编。租约须在池重置或代数回绕前归还；不要把池内 token 当全局句柄。[回环夹具](../tests/loopback_fixture.h)每端 2 DATA + 1 CONTROL、步长 1232；这些和模型容量都不是各档位的产品内存承诺。

## 已测到哪里

- 本地 Linux 上，[tests/acceptance.sh](../tests/acceptance.sh) 的 GCC、Clang 各跑 `tiny`、`standard`、`full`、`trimmed`，**8/8 通过**。前三组执行 verify；裁剪组连续切换开关，核对预期 PASS/SKIP 和恢复。[提交 `b6766d05f7cd4853550f9ab0f09d76fe26000cc2`](https://github.com/qlzqhhh/p2p-core/commit/b6766d05f7cd4853550f9ab0f09d76fe26000cc2) 的 [GitHub Actions 运行 `52810195768`](https://github.com/qlzqhhh/p2p-core/actions/runs/52810195768) 已在远端验证同一矩阵，**8/8 通过**。
- [11 个目标](../tests/verify.sh)仅以 `-ffreestanding -fsyntax-only` 检查 Packet 布局和元数据翻译单元，再比对[历史输出](../tests/results.txt)。不是 11 套库的编译链接、模拟器或实机收发。
- [05b 同次对照](packet_pool_benchmark.md)：Linux x86_64、GCC 11.4、`-O2`，99.9% DATA 占用时扫描/FIFO 中位数为 450.56/13.49 ns 每次获取归还；空池为 11.70/13.45 ns。只测连续占用前缀，不读写包体。
- [B0–B6 同次对照](layer_benchmark.md)：Linux x86_64、GCC 11.4、`-O2`，单线程 IPv4 回环、一个在途包，64–1200 字节，126 轮核验 378 万包。1200 字节时 B5/B6 接收中位数 453234/446917 PPS。B6 仅在 B5 上增加 TX 计划检查与扣减，绑定和补充不计时。不是饱和、跨机、安全会话或真实中转测量；基准不是 CI 阈值。

## 待做迭代（建议顺序，不是已实现功能）

每步先写容量、失败行为和清理测试，保留 Tiny 裁剪路径。下列编号仅用于交接，不分配协议编号。

| 迭代 | 先决条件 | 最小交付及验收 |
|---|---|---|
| S1 Session → Engine | 13 的同步状态、07 的有界队列；先确定模型所有者与事件提交规则 | 先做内部适配器；测试队列满时不丢状态通知、不重复连接或关闭，取消后迟到结果无效，停止后槽回收 |
| S2 Path → 真实端点 | S1；先确定候选验证、socket 所有权和在途引用排空规则 | 两组不同端点切换，sid 保持、代数变化；旧失败不影响新路径，无路径时按预算恢复或关闭 |
| S3 Data Plan 收发 | S2；先定有效载荷计算、接收映射、背压及预算重置时机 | 将 TX 计划绑定实际目的端点，RX 只交付匹配会话；覆盖旧代、超限、池耗尽、关闭，重测 B5/B6 |
| S4 受控双节点 | S3；仅隔离环境、固定授权测试对端、约定最小测试帧 | 从同进程推进到两个独立进程，再到两台受控主机；双向回显，核验错误来源、超时、断开与资源归零。模拟许可不作为生产认证 |
| S5 RDV | S4；先单独评审事务、候选边界、过期、授权与协议版本 | 先接入 15 内存夹具，再做隔离网络协调；测试迟到/重复、协调断开不破坏已有路径。业务包不经 RDV |
| S6 认证与安全会话 | 先单独评审身份、信任来源、成熟安全库、握手和降级规则；需 S4 受控互通环境 | 区分协调授权与端到端认证；未认证不交付，换路保持安全状态，验证拒绝、过期与版本互通。对外开放前必须完成 |
| S7 授权中转 | S2、S5、S6；先定独立 Relay 合同、配额、租期与撤销 | 只为授权会话转发，实测直连与中转互切、超额拒绝、到期释放和同安全配置吞吐 |

**平台分开验收。** 先保留 Linux POSIX 回环基线。每个目标单列前端、目标编译链接、模拟器运行、实机验证四级证据，不跳级声明支持。

| 待做目标 | 前提与首个验收点 |
|---|---|
| Linux 其他架构、嵌入式 | 准备目标 sysroot 和 libc；分别验证 i686、ARM32/64、MIPS 大小端的对齐、时间、资源和实际 UDP 收发 |
| Android | NDK/Bionic 工具链和设备就绪后，先验证前后台、网络变化和回环清理 |
| macOS/BSD | 先取得原生构建运行环境，替换 GNU 链接器专用测试手段；先验 POSIX/poll，再评估 kqueue |
| Windows | 独立 Winsock 生命周期、错误映射和句柄测试；先实现 readiness，再另审 IOCP/APC 的取消、终态和销毁 |
| Web/WASM | 先确定[宿主 Transport 与网关边界](web_boundary_v1.md)，再测非阻塞推进、背压与关闭；不假定浏览器可直接使用原生 UDP |

另外立项：外部 arena 与资源查询、完整 SDK ABI 冻结、协议字节表与历史样本、STUN/穿透、IPv6 端到端与 TCP、设备接入、批量 I/O、[Completion 请求池](io_contract_v1.md)及高级缓冲 API。先明确兼容、所有权和资源预算，再按独立需求实现；未通过安全和互通门槛前不部署公网服务。
