# 实现状态与交接（验收 2 · 至 S3）

**当前交付是可裁剪的 C99 静态库和本地验证程序，不是完整 P2P SDK。** S1 将内部会话状态接入 Engine；S2/S3 在同一进程内验证两组真实 UDP 回环端点。没有双端对称协议、跨进程或跨机互通证据，内存 RDV 仍独立。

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

1. Standard 的 `work/` 下，`phase08-loopback`、`phase13-session`、`phase14-plan`、`phase15-rdv`、`session-engine`、`dual-loopback` 六个目录的 `test.txt` 都应 PASS。若不符，先检查[模块依赖](build_profiles.md)，不要把预期外 SKIP 计为通过。
2. **从 S4.1 开始：先定义双向测试帧和两端标识映射。** 不能直接把 S3 两个发送端对接。不要同时扩展公共 ABI 或引入网络服务。
3. 改动后复跑[完整 8 格矩阵](acceptance.md)；改数据面时再单独执行 `make bench-packet-pool`、`make BUILD_PROFILE=standard bench-layers`，记录编译参数、核绑定、负载和同次对照。下一次 `make clean` 前保存日志。

## 哪些代码已经存在

| 范围 | 实际实现与证据 | 不包含 |
|---|---|---|
| 基础库 | [元数据](../core/metadata.c)、[Engine](../core/engine.c)、[poll 与事件](../core/engine_poll.c)、[POSIX UDP](../pal/socket/udp_posix.c)、[poll 就绪等待](../pal/poller/reactor_poll.c)、[定时器](../net/timer.c) | 自动创建业务连接、后台线程、跨线程唤醒、异步完成后端 |
| Packet 与 05b | [View](../buffer/packet_view_internal.h)、[Ref、租约与池](../buffer/packet_ref_internal.h)、[实现](../buffer/packet_ref.c)。保留首空槽扫描，显式选用索引后 DATA/CONTROL 两个 FIFO 独立，初始化 O(N)，获取和归还 O(1) | 不是全局默认切换；无并发池、异步请求池或公开零复制接口 |
| 08 受控双节点 | [夹具](../tests/loopback_fixture.c)接入两个 Engine 和本机 IPv4 UDP 端点；[测试](../tests/engine_loopback.c)覆盖截断、来源过滤、空包、池耗尽、背压与清理 | 夹具持有 socket，来源地址过滤不是身份认证；不是跨机 SDK |
| 13 Session/Path | [内部声明](../internal/session_model.h)、[模型](../path/session_model.c)、[单测](../tests/session_model.c)。单所有者、一次清零，8 个会话共享 16 个路径槽；显式允许且模拟验证通过才可加入已检查路径。拒绝后仍待定，可关闭取消 | 单独使用模型时同步返回事件类型，由 S1 适配器负责投递；不做实际探测、自动择路或恢复超时 |
| 14 Active Data Plan | [测试适配器](../tests/plan_fixture.h)在活动路径选定后绑定计划；[回环测试](../tests/plan_loopback.c)验证发送准入，B6 测其逐包开销 | 仅 TX，未做 RX 会话匹配；逻辑直连切中转仍使用同一对 socket，不是实际转发 |
| 15 内存 RDV | [仅测试代码](../tests/rdv_loopback.c)：每次尝试只允许两个指定对象，各发布一次从本地 socket 读取的回环候选；双方发布后交换并用 UDP 回显。注入时间验证未就绪、拒绝、重复、超时与迟到 | RDV 本身没有发网络包，不依赖 13/14；没有服务端、登记协议、凭据验证或 NAT 穿透 |

### 验收 2：库与夹具的边界

| 阶段 | 已实现与验证 | 边界 |
|---|---|---|
| S1 · 库内 | [适配器](../path/session_engine.c)由调用方提供固定存储，绑定单个 RUNNING Engine。选路、恢复、关闭先发布事件再提交模型；队满返回 AGAIN，状态、代数和输出不变。[单测](../tests/session_engine.c)覆盖重试、取消、停止与销毁 | 不增加公开 API。停止清槽并解绑，保留标识计数器，不逐个补 CLOSED；授权仍是本地模拟。见[提交合同](session_integration.md) |
| S2 · 仅测试 | [双路径夹具](../tests/dual_fixture.h)持有两组独立回环 socket，Engine 借用本地端。切换保持 sid、更新代数和 watch token；迟到失败不破坏新路径。注入测试时钟验证失效后恢复或到期关闭 | DIRECT/RELAYED 是标签，没有中转服务器、网络探测或自动恢复策略 |
| S3 · 仅测试 | [实现](../tests/dual_fixture.c)在 TX 核对活动路径、代数和许可端点，计划准入后扣尝试预算；RX 在读包前检查普通事件位和 DATA 槽，不足则 AGAIN，匹配后复制发布带本地 sid/path 的 DATA。[测试](../tests/dual_loopback.c)覆盖背压、旧代、错误来源、截断、换路和关闭 | 仅此夹具将计划与端点关联。队满重试不保证 UDP 无丢包；不是多会话路由或身份认证 |

**S3 是非对称测试帧。** Engine → 模拟对端只发裸载荷；模拟对端 → Engine 额外前置 16 字节（本机序的两个 `uint64_t`：接收侧 sid、选路代数），有效载荷 0–1200 字节。标签用于区分切回同端点后的旧包，不提供防重放或跨机线格式。双方没有协商这些值。

**模型生存期。** 句柄仅在本模型内有效。保存选择返回的新代数，迟到失败按代数核对。要保持活动路径，应先显式切换再删除旧路径；直接失去活动路径会进入恢复，等待显式选择或关闭。关闭立即回收该会话的槽，标识不在关闭时重置。这只适用于无异步在途引用的模型。

**计划计费。** 每会话槽一个固定记录，不逐包搜索。快照借用地址不变且存活的模型，同一代的载荷上限和尝试预算各为 1–65535，夹具限制载荷至 1200 字节。副本共享余额，重复绑定不补充。超限返回 `P2P_TOO_LARGE` 且不扣；准入一次扣一次，含空包和随后池或 socket 失败。耗尽返回 `P2P_AGAIN`，所有者显式重置而非累加。换路、活动路径失效或删除、关闭后旧快照不可准入或补充，切回和复用槽也不例外。这不是拥塞控制。

## 资源与 ABI：设计合同和现状的差异

- **公开符号。** [架构附录 A](ARCHITECTURE.md) 列 26 个基础函数；当前公共头只声明并实现 9 个：`p2p_abi_version`、`p2p_strerror`、`p2p_create`、`p2p_state`、`p2p_start`、`p2p_stop`、`p2p_poll`、`p2p_next_event_v1`、`p2p_destroy`。没有 `create_in`、能力查询、配置/绑定、唤醒、网络变更、会话控制、发送、路径查询或统计接口。枚举、结构和静态库中的内部符号不代表公开功能。
- **版本。** 创建传编译期 `P2P_ABI_V1`（`0x00010000`）；[校验](../internal/abi.h)要求主版本非零且相同，库次版本不低于调用者要求。[测试](../tests/metadata.c)覆盖错误码和版本规则。该值不保证附录全部可用，更不是 RDV、Relay、Wire 或安全协议版本。未完成完整导出、跨版本二进制或协议互通验证。
- **Engine。** [创建](../core/engine_resources.c)用一次固定大小的 `calloc`，不支持外部 arena；启动时首次推进还会为 waitset 和三张表另做四次分配，停止或销毁时释放。不能称为全程一次分配或无堆。按[内部常量](../internal/engine.h)，16 项复制 FIFO 每项最多 2048 字节，单载荷区即 32768 字节，另计头、状态和等待资源。普通发布最多占 15 项，为 STOPPED 留一项。16 个定时器槽，8 个监听槽；每轮最多处理 1 个到期任务及 8 个就绪通知。无等待依赖时合法 poll 返回 `P2P_UNSUPPORTED`。
- **Packet。** [合同](packet_contract_v1.md)中的 View 在 32/64 位通常为 12/16 字节，Ref 固定 8 字节；均非公开 ABI 或线格式。池由调用方提供 slab、代数和占用表并串行使用；索引模式还需独立 `uint16_t` 数组，每槽 2 字节，不足则失败。05b 本机内部池结构从 40 增至 56 字节，两种模式都需重编。租约须在池重置或代数回绕前归还；不要把池内 token 当全局句柄。[回环夹具](../tests/loopback_fixture.h)每端 2 DATA + 1 CONTROL、步长 1232；这些和模型容量都不是各档位的产品内存承诺。

## 已测到哪里

- 本地 Linux：[验收脚本](../tests/acceptance.sh) GCC、Clang × tiny、standard、full、trimmed **8/8 通过**。前三组执行 verify；裁剪组连续切换并核对 PASS/SKIP、残留二进制与恢复。本轮工作区日志在源码目录外 `sprint/s30/`：`{gcc,clang}-{tiny,standard,full,trimmed}.log`；基准环境见 `bench.log`，原始轮次和汇总见 `report.txt`。
- 远端 CI 已分别确认成功：S1 `4f81db6`、S2 `719afa3`、[S3 `d8fd30d` · Actions 52887445675](https://github.com/qlzqhhh/p2p-core/actions/runs/52887445675)。仅代表各提交的 CI 任务，不包含基准或 S4。
- [11 个目标](../tests/verify.sh)仅以 `-ffreestanding -fsyntax-only` 检查 Packet 布局和元数据翻译单元，再比对[历史输出](../tests/results.txt)。不是 11 套库的编译链接、模拟器或实机收发。
- [05b 同次对照](packet_pool_benchmark.md)：Linux x86_64、GCC 11.4、`-O2`，99.9% DATA 占用时扫描/FIFO 中位数为 450.56/13.49 ns 每次获取归还；空池为 11.70/13.45 ns。只测连续占用前缀，不读写包体。
- 本轮按[分层基准口径](layer_benchmark.md)重测：Linux x86_64、CPU 7、GCC 11.4、`-O2`，单线程 IPv4 回环、一个在途包，64–1200 字节，126 轮核验 378 万包。1200 字节时 B5/B6 接收中位数 544087/544710 PPS。两者范围重叠，不能推断提速。B6 仅比 B5 多 TX 计划检查与扣减，不计绑定、补充、S3 双路径 RX 或切换；不是饱和、跨机、安全会话或真实中转测量。

## S4 下一轮清单（待做，按顺序验收）

仅使用隔离网络和固定授权测试对端。每步先写失败和清理测试；模拟许可不能代替认证。

1. **S4.1 对称帧。** 在 tests 内约定双向相同的测试版本、固定字节序、长度、会话关联值与选路代数映射；本地 sid 和 path 不要求两端相同。先用两端不同标识验证双向编解码，覆盖空载荷、上限、超限、短帧、错误版本和旧代；非法帧不得产生 DATA。
2. **S4.2 本机双进程。** 各自创建 Engine、socket、池和独立状态，显式配置双方回环地址和端口，不共享内存。由两端分别发起有序号的请求并回显，设置总超时。逐包核对内容、长度、本地 sid/path、收发计数和双方退出码。
3. **S4.3 失败与回收。** 验证错误来源、切回旧端点、队满和池耗尽；再让一端不响应或提前退出。要求无错投或重复交付，超时后有界退出，正常停止读到 STOPPED。核对两端 watch、socket、会话槽、租约和子进程均已回收，重复启动无残留。
4. **S4.4 两台受控 Linux 主机。** 本机通过后才显式启用隔离网地址，重跑双向、错误来源、超时及断开用例。记录双方提交、构建参数、地址、计数、退出码与日志；环境不足标为未测，不用回环或 CI 替代。
5. **回归。** 将本机确定性用例及裁剪预期加入[验收脚本](../tests/acceptance.sh)，再跑本地与远端八格矩阵。跨机结果单列，性能对照单列；不将测试帧发布为产品协议。

## S4 之后（待评审）

| 迭代 | 先决条件 | 最小交付及验收 |
|---|---|---|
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
