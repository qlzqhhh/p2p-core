# P2P Core：架构基线与维护手册

**设计基线 V1 · 文档 1.3 · 状态：架构评审稿，非已发布 SDK**

适用对象：第一次接手项目的开发者、代码审查者，以及只能读取少量上下文的 AI 助手。本文可以单独保存。末尾附 C99 接口快照，不需要翻聊天记录。

**项目定义：**用 C99 和操作系统原生 Socket 做可裁剪的 P2P 报文通信库。先验证 IPv4 UDP，再逐步增加直连方式、中转、平台和接入设备。虚拟组网是可选应用，不是核心运行的前提。性能优先考核连接建立后的持续收发，不能用连接速度替代吞吐量指标。

**1.1 决策：第一性能目标是连接建立后持续收发的效率。** 在正确性、安全性和设备内存上限不变时，优先提高接收端有效 PPS、降低每包 CPU 成本，并对照吞吐量、丢包和 P99 延迟。打洞、注册、协商以正确、可维护、不阻塞数据面为准，不为它们增加逐包开销。Relay 转发业务包也属于数据面。四角色见 §3.1，STUN 见 §4.1，下一轮接口评审见 §5.4。本文档修订不改变 SDK ABI。

**1.3 新增**：六项数据面初步合同（Packet View、Storage、Pool、所有权、Fast Path、低延迟）；三类 PAL 执行后端（Readiness、Completion、Host-driven）；IOCP/APC/Web 的稳定边界。具体新函数签名仍未冻结，未修改附录中的基础 SDK ABI。

### 怎么读

- **修缺陷或提速**：先读第 1、2 节，再按表只读对应章节和第 12 节。不要先重构。
- **增加功能**：读第 3 节依赖图、第 9 节扩展方式和第 10 节兼容规则。
- **移植设备**：读第 6～8 节。区分“换操作系统”和“换业务数据入口”。
- **准备发布**：读第 10～13 节。附录 A 是接口快照，附录 B 是未定事项。

文中 **必须** 表示违反后需要架构评审；**建议** 表示可用测量结果说明例外；**提案** 表示还没有进入头文件。目录名是推荐落点，不表示已有源文件。已有头文件只有声明，不表示实现、实机兼容、性能达标或网络协议已冻结。

## 1. 给维护者和 AI 的最小修改规则

> 可以更换实现，不能悄悄改变调用者看见的行为。要改合同就单独提案，不要夹带在修复或性能提交里。

| 编号 | 必须保持的约束 | 反例 |
|---|---|---|
| R01 | Core 不依赖具体平台、网卡、GUI、第三方网络运行库 | 在 `session.c` 里包含 `windows.h` 或打开 TUN |
| R02 | Session 是逻辑会话，Path 是可换的传输路径 | 中转切到直连时重新分配应用的 sid |
| R03 | 控制面决定策略，数据面使用已选结果 | 每个包遍历插件、重选路径、查配置字符串 |
| R04 | 每块缓冲区任何时刻只有一个负责释放的所有者 | 提交成功后应用继续写入，或失败后 SDK 仍保留所有权 |
| R05 | 队列、会话、候选、路径、定时器、外借缓冲均有上限 | 过载后无限制扩容、无上限重试 |
| R06 | 默认单线程驱动；只有明确声明的接口可跨线程 | 后端暗中创建每连接一个线程 |
| R07 | 已发布 ABI、协议编号、错误语义、所有权规则不改义 | 为省复制把 `p2p_send` 改成借用用户指针 |
| R08 | 线格式独立于 C 内存布局 | 把本地结构体直接传上网，或把指针当远端 ID |
| R09 | 无必需能力就明确失败；安全要求不能自动降级 | 安全部件被裁剪后生产连接改走明文 |
| R10 | 普通 SDK、授权接入、网络配置、只读诊断分离 | 打开 SDK 实例就修改全局路由和 DNS |
| R11 | 优化必须保留可比较的基线和正确性测试 | 以关闭认证或丢弃小包换取更高 Mbps |

**任务执行顺序**：复述目标和不改项 → 找到最小负责模块 → 复现缺陷或记录基线 → 只改必要实现和测试 → 运行验证 → 报告差异与未验证项。若无法保持上述约束，先写变更提案；没有批准不要更改公共合同。

### 1.1 决策优先级与反向设计法（1.3）

先保证正确性、授权、安全和资源上限。在此范围内按以下次序决策：

1. **传输效率**：同时看接收端有效吞吐、每包 CPU、满载 P99 排队与端到端延迟、丢包、内存峰值。先说明目标设备、包长与负载；不能靠积压换吞吐或靠丢包换低延迟。
2. **兼容和扩展**：稳定应用语义、内存归属和跨平台能力边界。统一语义，不强求所有后端使用相同函数签名或内部结构尺寸。
3. **特殊功能**：浏览器、并行多路径、可靠通道、QoS、额外 Codec，按需实现。
4. **普通功能**：状态展示、详细日志、工具界面，从控制事件与统计快照读取，不让 UI 驱动数据面。

先画约束最不同的收发时序（单线程 UDP、完成式 I/O、浏览器宿主、排队重传），逐一问：谁持有数据、何时可回收、过载怎么办、由谁驱动进度、是否需要对端配合？只有答案会改变现有边界时才新增合同。能由后端私有实现解决的，不增加公共接口。逻辑职责分开，实际执行尽量扁平；不强制每个包经过通用调度器、链表、队列、插件表或额外线程。

**现在决定**：缓冲租约、异步完成、可写通知、外部驱动、消息与流的区别、路径容量和发送预算。**暂不冻结**：调度算法、重传格式、多路径策略、浏览器具体后端、私有结构尺寸。预留能力不等于预分配字段或发布空接口。

### 1.2 结构稳定政策

基础 Packet 采用“固定 V1 布局 + sidecar 扩展”策略。`p2p_packet_view_v1` 和 `p2p_packet_ref_v1` 一旦进入实现基线，不再追加字段、不改变字段含义、不把平台结构塞入其中。32/64 位 `View` 的 `sizeof` 可因指针宽度不同，这是预期的内部实现差异；需要跨位数稳定尺寸的队列、日志或公共记录使用无指针的 Ref/定宽记录。若以后确实需要新语义，增加 `*_v2` 或外置元数据，而不是修改 V1。

这六项合同先冻结“边界和生命周期”，不冻结所有函数名字和优化算法。冻结后可以改池实现、内联方式、环形队列和平台后端，但必须通过同一组所有权、边界、完成和性能测试。

## 2. 修改导航：先找到负责模块

| 需求或现象 | 从哪里查、允许改什么 | 默认不动 | 最小验收 |
|---|---|---|---|
| 老路由器小包 PPS 低 | `data/`、`buffer/`、实际 PAL 收发后端，见第 5、12 节 | SDK、Wire、RDV | 同设备同包长前后对比；数分配和复制 |
| 切换中转后重复断线 | `path/` 选择和 `core/session` 状态，见第 4 节 | Node ID、应用接口 | sid 不变；旧路径的迟到事件无效 |
| 某系统 UDP 截断或误报断线 | `pal/socket/` 的错误转换，见第 6 节 | 数据协议 | 零长、截断、AGAIN 各自有测试 |
| 增加 macOS、ARM32、MIPS | 先复用后端，改 `pal/`、工具链和平台测试 | Session、Wire | 实机收发和布局测试，不只编译头文件 |
| 接入已有 Windows 回环应用 | `nal/windows/` 或 `nal/common/`，见第 7 节 | PAL 的通用 Socket 签名 | 声明真实帧语义，不改变系统配置 |
| 新增虚拟设备、Android VPN | `nal/<os>/` 和宿主桥；需要时另接 NCM | RDV、打洞策略 | 开关、权限拒绝、退出恢复 |
| 增加 IPv6、TCP | 分别补地址族或传输后端、候选兼容规则、能力位 | `p2p_connect/send` 的签名 | 新旧节点互通；TCP 覆盖拆包、粘包、短写 |
| 新增候选来源或连接策略 | `candidate/` 或 `traversal/` + 注册配置 | 已有路径的逐包发送代码 | 成功、失败、取消、迟到结果 |
| 自定义业务消息格式 | `codec/` + 协商 ID + 固定测试向量 | Socket、Relay 外头 | 旧格式仍能解码；空间不足明确失败 |
| 增加安全实现 | `security/` 适配成熟实现及配置 | 公共发送语义 | 不兼容明确失败；认证失败不交付 |
| 增加协调服务或中转 | `rdv/` 或 `relay/` 提供者及协议测试 | 对端业务 Codec | 授权、超时、配额、断开、回退 |
| 增加日志或监控 | `observer/` 或 `nd/` 只读诊断 | 数据内容、路径选择 | 关闭后无逐包格式化，不记录密钥和业务明文 |

表中“默认不动”不是禁止修真正的跨层错误。若根因在别处，写出证据和最小跨层变更范围，不要复制一套旁路框架。

## 3. 分层与依赖方向

```text
宿主应用（命令行、GUI、守护进程、嵌入式程序）
  ├─ 直接调用 SDK                                      [最小部署]
  ├─ NAL：应用、IPC、回环、TUN/TAP、系统网络扩展 → SDK [可选]
  ├─ NCM：只管理获授权的地址、路由、DNS、MTU          [可选]
  └─ ND：本机网络状态和只读诊断                         [可选]
                         ↓
SDK：普通复制 API | Buffer 扩展（提案）| 扩展查询（提案）
                         ↓
Core：控制面 ──发布活动路径上下文──→ 数据面
      控制面 ←──报告失效、拥塞、MTU 变化── 数据面
                         ↓
共享基础：Packet Pool / Socket Manager / Reactor / Timer
                         ↓
PAL：Socket、等待、时间、内存、系统熵、可选网卡和 DNS
                         ↓
操作系统公开接口或经验证的独立后端
```

箭头表示调用或事件方向，不是每个包都要经过的函数层数。**NAL 是 SDK 的使用者，Core 不调用 NAL；NCM 和 ND 也不是数据包的必经层。** 宿主负责把设备事件和 SDK 事件接起来。旧名称 DAL（设备适配层）并入 NAL，不再额外创建一层转发。

建议目录：

```text
include/       p2p.h；可选扩展头单独放，普通用户只包含 p2p.h
internal/      pal.h、对象私有声明、内部函数表
core/          engine、peer、session、channel、选项、事件
net/           socket_manager、dispatcher、reactor、timer
buffer/ data/  报文描述、内存池、活动路径和快收快发
candidate/ traversal/ path/   地址来源、连接策略、路径决策
transport/ rdv/ relay/        报文传输、协调客户端、中转客户端
protocol/ codec/ security/    线格式、业务编解码、安全提供者
pal/           socket、poller、clock、memory、random、interface
nal/ ncm/ nd/  接入、网络配置、诊断；可全部不编译
servers/       rdv 和 relay 服务端，可同进程，逻辑分离
profiles/ tests/ docs/        构建配置、测试、版本和注册表
```

服务端可以共用 PAL、定时器、编码器，不依赖完整客户端。Tiny 和 Full 共用同一份 Core，不复制两个代码分支。

### 3.1 一套源码、四个独立角色

| 角色 | 负责 | 不要求 |
|---|---|---|
| Client | 建立和维护会话，收发应用数据，按需调用 STUN 客户端 | 在本机启动服务器 |
| RDV | 节点登记、授权连接协调、候选交换 | 转发业务载荷 |
| Relay | 为授权会话分配受限中转资源并转发 | 解析内部业务协议 |
| STUN | 按标准 Binding 请求返回所观察到的来源地址和端口 | 启动 RDV、Relay 或客户端引擎 |

构建目标：Client Only、RDV Only、Relay Only、STUN Only、Server All（后三个服务端）、Full（四角色）。角色集合与 Tiny/Standard/Full 性能档位是两个维度，构建配置建议分别命名 `ROLES` 和 `PROFILE`，禁止用单个 FULL 标志隐式开放服务。

运行时仅可启用已编译的角色；服务器须明确开启。每个角色独立配置、启动、停止、统计和释放资源。可同进程共用 PAL、事件循环、定时器、内存池基础实现和协议编码工具，也可分机部署。共用代码不等于共用监听端口、身份、内存额度或强制链接整个 Core。分别验证六种构建、未编译角色启动失败和停止单个角色不影响其他角色。角色管理 API 尚未冻结。

## 4. 控制面、对象和故障恢复

| 对象 | 它是什么 | 所有者和销毁规则 |
|---|---|---|
| Engine | 一套独立运行环境 | 宿主创建和销毁；不得用全局变量保存当前会话 |
| Peer | 已知节点，标识与 IP 无关 | 节点管理器；ID 不是认证凭据 |
| Session | 本地逻辑会话，有身份、安全状态和通道 | 会话管理器；同实例中 sid 不复用，0 无效 |
| Channel | 一条会话内的业务标签 | 随会话释放；不自动提供可靠、有序语义 |
| Candidate | 候选地址、地址族、传输、关联绑定 | 候选管理器；地址不等于路径已通 |
| Path | 一条可用或待验证的直连/中转路径 | 路径管理器；切换后旧路径等在途引用结束再回收 |
| Socket | 系统网络资源 | Socket Manager 统一持有，最后一个使用者退出后注销并关闭 |
| Packet | 一块有界数据及其偏移描述 | 见第 5 节，不随便跨模块释放 |

**建立连接的职责链**：RDV 协调双方授权和信息交换 → 候选模块报告可用地址 → 策略模块报告路径检查结果 → Path Manager 选路 → 安全提供者完成必要的对端验证 → Session 发布可发送状态。实际步骤可并行，但未授权或未满足安全要求不能交付业务数据。策略模块不能直接设置 `session->connected`。

- 同一本地 UDP 绑定可由候选收集、检查、收发共享；不能让不同模块各开一个临时 Socket，再假定它们有相同映射。即使复用也不能保证所有网络都可直连。
- `DIRECT_ONLY` 不申请中转；`AUTO` 可直连优先或并行准备中转；`RELAY_ONLY` 不发布直连路径。策略与模式分离。直连不保证成功。
- 尚有有效路径时，RDV 掉线只报告协调服务状态，不直接销毁会话。中转切直连发 `PATH_CHANGED`，不是第二次 `CONNECTED`。没有路径时进入 `RECOVERING`，恢复预算耗尽才关闭。切换不承诺无丢包、无乱序。
- 所有异步结果带会话或槽位代数，忽略已取消、已过期、旧网络环境的结果。旧路径失败不能清除新路径。关闭前取消定时器、停止新提交；完成或取消在途操作后再释放其资源。

**场景验收**：A 经中转连到 B，获得 sid 41；直连可用后仍为 41；直连断开且中转仍可用，恢复中转仍为 41。日志应只有一次首次 `CONNECTED`，路径变化可多次，正常结束恰好一次 `CLOSED`。41 只是 A 的本地句柄，不要求 B 也使用 41。

### 4.1 STUN 公网映射识别（接口需求，不是现有导出）

`p2p_add_server` 已预留 `P2P_STUN`，这只是配置服务器，不是查询映射的接口。`candidate/stun/` 是客户端候选来源，`servers/stun/` 是独立服务端。Client Only 可以查询外部 STUN，不必编入 STUN 服务端。

- **发起**：异步指定本地绑定 ID、地址族及已配置的服务器，返回请求句柄，支持取消和超时。由 Socket Manager 借出实际业务绑定，不另开临时 Socket 代替它。先实现 IPv4 UDP，再扩展 IPv6、多网卡、多绑定和多个服务器。
- **结果**：按绑定与服务器查询缓存快照，记录本地端点、观察到的映射 IP 与端口、观察服务器、网络代数、观测时间、有效状态。成功、变化、过期、失败通过可选事件报告；过期或旧网络的迟到结果不得覆盖新值。
- **解释**：这是该绑定相对于该服务器的观测，不保证其他目标看到同一映射，也不证明能直连。NAT 行为检测单独作为可选能力；证据不足返回未知。标准 Binding 参考 RFC 8489，不套自定义业务头。
- **验收**：同一绑定多次查询、两个绑定结果隔离、超时取消、网络切换及变化通知。STUN 不在已连接后的逐包路径内。具体函数签名、事件编号、结果布局留待扩展接口评审。

## 5. 数据面：逻辑分层，不重复搬运数据

### 5.1 活动路径上下文

连接建立、MTU 变化、重新协商、换路或安全上下文更新时，控制面准备好：路径 ID 和代数、绑定引用、下一跳、已选传输与编码器、安全上下文引用、头尾空间、最大业务负载。校验完整后一次发布。在默认单线程中于两次处理之间替换；若将来并行，必须另行证明引用和回收安全，不能仅替换裸指针。

```text
发送：获取有效会话 → 读取已选路径 → 校验长度与容量 → 编码和保护 → 提交 → 完成回收
接收：取得报文 → 长度与边界检查 → 查会话 → 验证和解码 → 交付或丢弃 → 回收
```

热路径不遍历候选、不查插件名字、不解析配置文本、不逐包同步写日志、不因多一层抽象新建线程。协议可分文件，但不为每一层新分配整个包。优先清除整包复制、分配、线程切换和多余系统调用，再测是否值得消除函数指针。

### 5.2 Packet 不变量

```text
base → [ 前部空闲 headroom ][ 有效数据 length ][ 后部空闲 tailroom ]
        <---- offset ---->  ^ data = base + offset
        <---------------- capacity --------------------------->
```

`base` 指向有效存储；`offset <= capacity` 且 `length <= capacity - offset`。先验证再相减，避免无符号回绕。`push/pull` 改前端，`put/trim` 改尾端；操作失败必须保持原状态。当且仅当缓冲可写、独占且空间足够时允许原地修改。只读或共享存储不得强行写入。

例：容量 2048、偏移 128、有效数据 1400，尾部尚有 520。前置 16 字节后偏移 112、长度 1416，原始 1400 字节位置不变。**这只证明内存放得下，不证明网络发得出。** 最大业务负载还受路径 MTU、协议开销和传输限制。扣除开销时统一从同一层的 MTU 算起，禁止重复扣除或下溢。V1 默认不自动分片，超限返回 `P2P_TOO_LARGE`。

前后空间、对齐、是否支持原地操作由各模块声明，控制面按实际组合预计算。换路后重新校验已排队包；缓冲不足时走明确的有界后备方案或失败，不能截断和越界。已入队后无法发送的包计入本地丢弃统计。不可重用已失效的安全上下文。

### 5.3 所有权表

| 操作 | 成功 | 失败 |
|---|---|---|
| 普通 `p2p_send` | SDK 已复制入队，调用者立即可改原数据；不是送达确认 | SDK 不持有输入 |
| `p2p_buf_acquire`（提案） | 调用者持有可写缓冲 | 无缓冲，按背压处理 |
| `p2p_send_buf`（提案） | 所有权转给 SDK，应用不得再访问 | 仍归调用者，可重试或释放；不得留下半编码的业务数据 |
| `p2p_next_event_buf_v1`（提案） | 有负载时调用者取得缓冲，用完释放一次 | 无转移 |
| 系统异步提交 | SDK 等完成或确认取消后归还缓冲 | 未提交的仍由提交方处理 |

缓冲必须归还原分配者。外借数量有限制；保留控制消息预算，池耗尽时不偷偷转向堆。Buffer 扩展在定义销毁时仍有外借缓冲的行为前不得发布。建议要求调用者先归还全部外借对象，并设计可检查的关闭流程。

**低复制不等于内核零复制。** 普通 API 保留一次明确复制；高级接口减少应用与 SDK 间复制。向量 I/O 避免拼接，批量 I/O 减少系统调用；仅在平台支持且实测收益为正时开启。部分批量提交仅回收实际完成的项，未提交项不能重复释放。加密仍有读写成本，须遵守所选安全实现的原地处理约束。

### 5.4 下一轮评审：从一块缓冲区走完收发闭环

先测原生 UDP，再按以下顺序定接口。以 Tiny 单线程、固定池、普通单包 I/O 为最小基线，批量和异步属于可选后端。以下是约束，不是已冻结的 API。

| 环节 | 要定的合同 | 验证重点 |
|---|---|---|
| Packet Buffer | 描述符、有效区、对齐、前后预留、可写性 | 起止边界、失败不修改、原地加头不搬载荷 |
| Packet Pool | 固定槽数、预分配、回收、控制预算、耗尽行为 | 稳态不逐包申请堆，峰值可测，无空闲槽不忙等 |
| 所有权 | 谁能写、成功何时移交、失败谁释放、取消如何收尾 | 同步、异步、部分成功、换路、销毁都只归还一次 |
| Fast Path | 建连预选处理函数与路径；热路径只做必要校验和收发 | 不逐包查注册表；无可选模块时不为其分配或复制 |
| PAL 最终接口 | 区分同步消费与异步完成，规定 AGAIN、截断、批量部分提交 | 不能把提交当完成；单包后端与优化后端语义一致 |

**发送**：应用在池缓冲中填写 → SDK 接管 → 使用活动路径 → PAL 提交 → 确认不再引用后归还。若 SDK 已接管而 PAL 报 AGAIN，仍由 SDK 持有并按有界策略处理，不能要求应用再释放。**接收**：从池取可写空间 → PAL 直接接收 → 校验并处理 → 交给应用或设备 → 使用完归还。所有丢弃路径也必须回收。普通复制 API 和高级 Buffer API 分开记账。

验收先看同机同配置下相对原生 UDP 的差距，再按 §12 逐项归因。即使调整控制面，也必须验证满负载时控制定时器没有饿死、数据面没有被慢操作阻塞。

### 5.5 Packet 最小视图与租约（内部候选，不是 SDK ABI）

```c
typedef struct {
    uint8_t *base;
    uint16_t capacity, offset, length, flags;
} pkt_view;
```

视图只描述可访问的字节区间，不单独代表所有权。`base` 指向稳定存储；调用者不能把栈上视图地址留给异步操作。32 位常见布局 12 字节，64 位 16 字节，按自然对齐，不用 `pack(1)`。这是描述符大小，不含载荷、池元数据、排队和异步资源。`flags` 没有需求时置零；不用位域承载跨平台语义。仅适用总容量（含头尾）≤ 65535 的单段数据。所有外部长度先用宽类型验证再收窄；超限明确拒绝或使用单独的大块后端，不能截断。大块批量收发不要把总批长塞进单包长度。

- **固定池**：同一池内的队列可用 `{uint32_t slot; uint16_t offset, length;}`，8 字节；容量、基址、步长由池提供。独占槽位在队列出队并完成前不能复用。槽号不是跨池或跨代数的全局凭据。用该表示替代队列中的完整视图，非每包永久再加 8 字节。实测地址计算与缓存开销后选择。
- **租约**：同步调用期内可借用视图；排队、异步或重传必须持有稳定的底层存储。固定池用持有槽位表示；外部内存由所属后端保存归还方法和上下文。只在确有共享的实现中增加引用管理，不能把裸指针当所有权。系统 I/O 完成与可靠层确认是两个期限；如两者都引用同一块数据，必须都结束才能复用。
- **热数据和冷数据**：热路径保留当前路径、收发实现、容量与安全状态引用等必需项；日志、候选、协商历史放冷侧。`Data Plan` 即 §5.1 的活动上下文，不再增加一层。一个会话同一时刻仅一个执行上下文写入；不为将来多核默认增加逐包原子操作。

### 5.6 低延迟是效率的一部分

背压限制本地占用；拥塞控制根据网络反馈调整可发送量；节奏控制决定何时发送以减少突发；可靠性决定哪些数据在失败后仍值得补发。这四者不能相互替代。V1 普通报文不隐式增加确认或重传。公网持续发送必须有与所用传输相适应的拥塞响应，不能把本地 Socket 可写当网络有余量。

立即发送前检查路径容量、可发送预算和本地提交额度；允许时直交后端，无须先入软件队列。受限时按合同返回背压，或在已接管后按有界策略排队；新数据不可绕过承诺顺序的旧队列。按字节、包数、等待时长监测积压。仅明确允许过期丢弃的数据可依时限丢弃，不悄悄改变可靠交付合同。已有传输负责拥塞控制时，优先使用其背压信号，不盲目叠加另一套控制环。统计区分应用已提交、系统已消费、对端已确认。

### 5.7 六项数据面初步合同

状态：架构初步建议，不是已发布 SDK ABI。目标是先固定数据面最容易被所有模块依赖的边界，后续实现可以优化，但不能静默改变语义。

#### 1. 六条原则

1. 描述符只描述数据，不承担 Session、Socket、所有权、重传、日志或平台对象。
2. 固定池的队列使用小引用；数据处理时再解析为 View，避免每个队列项携带完整上下文。
3. Tiny 稳态路径不逐包堆分配、不逐包释放、不复制整包、不为未启用功能保存字段。
4. 同步、批量、完成式 I/O 共享同一所有权语义，但不强行使用同一底层函数签名。
5. 所有异步引用都以租约或池槽位存活；收到最终完成前不可复用存储。
6. 新元数据放到按需 sidecar 或专用 Request/Provider，不向基础 Packet 无限追加字段。

#### 2. 两种固定表达

```c
typedef struct p2p_packet_view_v1 {
    uint8_t  *base;
    uint16_t  capacity;
    uint16_t  offset;
    uint16_t  length;
    uint16_t  flags;
} p2p_packet_view_v1;

typedef struct p2p_packet_ref_v1 {
    uint32_t  token;       /* pool-local slot + generation */
    uint16_t  offset;
    uint16_t  length;
} p2p_packet_ref_v1;
```

`p2p_packet_view_v1` 是处理视图：32 位指针平台通常为 12 字节，64 位指针平台通常为 16 字节。它的尺寸差异来自指针，不是字段增删；不使用 `pack(1)`。`p2p_packet_ref_v1` 是固定池队列引用，两个指针宽度下均为 8 字节。`token` 的具体位分配由池定义，至少要能识别槽位代数；不得把旧槽位引用当成新数据。

`capacity` 是整个 storage 容量，`offset` 是有效区起点，`length` 是有效长度；有效区为 `base + offset`，头空间为 `offset`，尾空间为 `capacity - offset - length`。检查时使用至少 32 位临时值确认 `offset + length <= capacity`，不能让 16 位加法回绕。V1 视图单段容量上限为 65535；大于它的流或巨型缓冲使用独立分段/流对象，不偷偷截断。

`flags` 只表示数据处理状态，第一版可以全为零；它不表示所有权，不放引用计数，不放锁。所有权由池、队列、lease 或 I/O request 管理。新字段需求必须增加新版本或 sidecar，不能尾部追加改变 `sizeof` 和偏移。

#### 3. Storage 与 Pool

- Tiny：创建时一次性分配固定 slab，按 `stride` 切成槽；池保存 `base/stride/count/headroom/tailroom`，Packet View 不重复保存这些值。
- 普通 MTU 可先评估 2048 字节槽位；实际槽位应按 `max_payload + 头空间 + 尾空间 + 对齐余量` 计算，不能把 2048 写成所有路径的协议上限。
- 需要多种大小时预创建 2～3 个固定 class，不运行中 realloc、搬移或压缩。Full 可按上限启用 class，但不做无限增长。
- 空闲环、接收就绪环、发送等待环、完成等待环使用 `p2p_packet_ref_v1` 或等价紧凑项，不存链表节点和平台对象。
- 控制面至少保留一组控制 Packet，数据面耗尽不能阻止关闭、心跳、错误和路径恢复。
- 外部设备/应用内存不强塞进固定池。使用有界 lease sidecar，sidecar 保存外部 owner、释放方法和上下文；只有外部存储才付出这项成本。
- 描述符与 storage 逻辑分离，但 Tiny 可以将 descriptor 和 slab 一起预分配；逻辑分离不等于每包两次 malloc。

#### 4. 所有权状态

状态是生命周期合同，不要求每个 Packet 保存一个状态字段：

```text
FREE → RX_IN_FLIGHT → RX_READY → APP_BORROWED → FREE
FREE → TX_OWNED → TX_PENDING → TX_DONE → FREE
FREE → RELIABLE_HELD ────────────→ FREE
```

同一时刻只有一个释放责任者。同步 `DONE` 之后 PAL 不再引用存储；`PENDING` 表示已受理且仍引用；`AGAIN/REJECTED` 表示未受理，提交者仍负责；最终错误或取消完成后恰好归还一次。应用借用接收 Packet 时不能提交发送或跨越销毁持有。

可靠传输如将同一线上的 Packet 保留用于重传，保留的是同一个 storage lease 和 sidecar 元数据，不能再次复制完整 payload；若安全协议要求重传相同密文，直接重发已完成的线包，不重新消耗序列号。可靠层的 seq、deadline、重传次数不进入基础 Packet。

#### 5. Fast Path

连接建立或换路时生成/发布 `Active Data Plan`：当前 TX/RX 实现、Path 引用与代数、MTU、开销、head/tail 需求、池 class、发送预算、背压状态和已选 codec/security 操作。数据包只读取这个已发布上下文，不遍历插件、不查字符串、不重选 Path、不新建线程。

Tiny 的 Data Plan 可以是静态结构和直接函数绑定；Full 可以是一次选择后的函数表。函数指针或函数表不能在每包查找。无 codec、安全或批量时，编译配置直接去除分支和存储。

推荐最短发送步骤：

```text
ref/view 获取 → 长度/预算边界检查 → 原地 push/保护 → PAL 同步或批量提交
→ DONE 立即回收，PENDING 转入 request/queue，AGAIN 按背压返回
```

推荐最短接收步骤：

```text
池槽接收 → 边界/来源/会话检查 → 原地验证/解码 → 交付或丢弃 → 回收
```

#### 6. 低延迟与吞吐

队列按包数、字节数和最长等待时间设上限；不以无限缓存换吞吐。拥塞控制、pacing、背压是传输效率的一部分，可以在 Transport/Flow 状态中实现，不必形成每包通用层。可靠重传仍是可选语义，不默认给普通数据添加 ACK 和复制。

在可立即提交时走 direct path；不能提交时才进入有界队列。数据面必须保留控制预算，满载时控制定时器不能饿死。统计至少分开“应用提交”“系统消费”“对端确认”，避免把本地入队速度当作网络送达速度。


## 6. PAL：换平台不换业务

使用 C99、定宽整数、原生非阻塞 Socket。基础 PAL 按构建目标选择普通 C 实现，不要求每个系统函数走插件表。系统头文件、系统错误号留在对应后端。公开 SDK 不暴露 `SOCKET`、`sockaddr`、系统 HANDLE。具体声明见附录 A。

| 组 | 基线职责 | 关键行为 |
|---|---|---|
| 环境、错误 | `pal_init/fini/native_error` | 多实例正确配对系统初始化；保存原生错误供诊断，核心只按统一错误判断 |
| 内存 | `pal_alloc/free/wipe` | 对齐、溢出检查、可靠清除；arena 不足报错，不隐式退回堆 |
| 时间、随机 | `pal_monotonic_ms/random`，可选 `wall_seconds` | 64 位单调毫秒算超时，墙钟不作定时器；系统安全熵不足明确失败 |
| Socket | `pal_open/bind/local/close/set_int/get_int` | 创建即非阻塞、不继承；句柄用 `uintptr_t`，0 可以有效；关前先注销 |
| UDP | `pal_udp_send/recv` | 数据报不可拆成流；零字节合法，截断整包丢弃；AGAIN 不忙等 |
| 等待 | `pal_wait_create`、`pal_watch_add/mod/del`、`pal_wait`、`pal_wait_destroy` | 默认水平触发；token 含槽位和代数；超时返回 0 项；中断按绝对期限重算 |
| TCP 可选 | 连接、完成检查、监听、读写、半关闭 | 就绪后检查连接结果；保留短写偏移；EOF 与 UDP 空包分开；独立分帧 |
| 网络可选 | 网卡枚举、`prepare_socket`、异步解析、唤醒 | 无 DNS 时只支持数字 IP；不得阻塞事件循环；要求的系统网络保护失败则停止使用该 Socket |
| **提案** | `pal_has`、向量收发、批量收发、外部事件源 | 启动时检测；无批量能力回落到单包收发，保持相同错误及所有权语义 |

平台选择：Linux/Android 可复用 POSIX Socket + poll/epoll；macOS/BSD 可复用 POSIX + poll/kqueue；Windows 使用 Winsock2 + select/WSAPoll。`select` 检查目标系统的描述符限制。IOCP 是完成通知，不能假设等价于就绪事件。普通 Windows HANDLE 也不能随意放进 Socket 等待集合。

移植顺序：先复用系统 libc（含 musl、uClibc、Bionic）或 Windows 公开系统库，再按体积实测决定是否引入独立 Linux 无 libc 后端。无 libc 还要验证启动、编译器辅助符号、32 位 time64、内存内建函数、熵源与真实链接依赖。Windows 和 macOS 优先公开稳定系统 API；不把私有系统调用当稳定 ABI。

**架构检查**：x86/AMD64、ARM32/ARM64、MIPS 大小端分别构建。不能用 `long` 当固定长度，不能把指针放进 32 位整数。外部记录自然对齐；线格式逐字段编码，避免未对齐解引用。平台支持分四级报告：头文件检查、目标编译链接、模拟器运行、实机验证。不得把前一级写成后一级。

### 6.1 就绪与完成并存，PAL 保留同步快速路径

现有 `pal_udp_send/recv` 保持同步非阻塞语义，不能返回成功后继续持有用户缓冲。批量和完成式 API 作为可选独立操作组；普通后端不构造异步请求。以下是语义提案，不是新增 C 导出：

| 提交结果 | 底层是否持有存储 | 后续动作 |
|---|---|---|
| DONE | 否 | 已同步完成，不能再向核心报告一次完成 |
| PENDING | 是 | 未来恰好一个终态：成功、错误或取消完成 |
| AGAIN / REJECTED | 否 | 调用方仍持有，不会再有完成事件 |

接收也遵循此合同，完成时返回实际长度、来源和截断状态。批量逐项说明受理范围与结果。请求对象只在需要时从独立有界池取得，携带操作 ID、代数、租约、后端状态。**代数防止旧结果误投，不保证原内存可以提前释放。** 发起取消不等于完成；退出时停止提交、取消、排空终态后再归还资源。若后端还会回访用户 arena，不得让 `destroy` 返回后仍依赖该 arena。实现前须验证与现有销毁语义相容。

Windows IOCP 与 Winsock 重叠 I/O 完成例程（APC）是不同的完成交付方式。IOCP 下同步成功仍可能投递完成包，后端按实际通知模式归一为一个终态。APC 依赖发起线程进入可警告等待，并保持线程存活；只记录完成，不在回调中重入用户逻辑。每个句柄固定一种交付策略，不混用。APC 不是保证更快的轻量 IOCP。不要向公共 Packet 添加 `OVERLAPPED`，不要把普通可读/可写事件当完成。

最小测试：立即完成、立即成功后仍有通知、排队后失败、取消与正常完成竞态、部分批量受理、关闭时有未完成接收、旧代数结果。每次受理恰好一次完成，池占用回到初值。

### 6.2 三类 PAL 执行后端

#### 1. 三种执行后端

这三个不是互相叠加的业务层，而是 PAL/Transport 的三种驱动方式：

| 执行后端 | 例子 | 核心特点 |
|---|---|---|
| Readiness | Linux epoll/poll、macOS kqueue、Windows select/WSAPoll | 就绪后调用同步非阻塞收发；适合 Tiny 基线 |
| Completion | Windows IOCP、Winsock Overlapped/APC、Linux io_uring | 提交后由完成事件收尾；Packet 需保持租约 |
| Host-driven | 浏览器 JS/WASM、GUI、游戏引擎、宿主事件循环 | 宿主投递事件和时间，核心做有限步推进 |

Vector I/O、batch I/O、registered buffer 是可正交启用的能力，不另外制造第四种事件模型。

#### 2. 保留的基础路径

现有 `pal_udp_send/recv` 保持同步非阻塞语义：成功返回时，PAL 不再引用调用者的 buffer；`AGAIN` 表示没有受理；错误不产生隐藏的完成事件。Linux epoll 和 Windows WSAPoll 可以直接复用该路径，Tiny 不分配 I/O Request Pool。

#### 3. 可选 Completion 路径

异步提交的统一语义为 `DONE`、`PENDING`、`AGAIN/REJECTED`、最终 `ERROR/CANCELLED`。已受理的操作必须恰好得到一个终态；取消请求不等于取消完成。Request 从有界 Request Pool 获取，单独持有 packet lease、操作 ID、代数、方向和平台私有对象。不能把 `OVERLAPPED`、APC 回调状态或 io_uring SQE 放入公共 Packet。

IOCP 由完成端口回收；APC 完成例程受发起线程和 alertable wait 约束，后端必须维护线程归属，不在 APC 回调中重入用户逻辑。IOCP/APC 不是“结构体字段”，而是同一完成合同的两种 Windows 后端。同步立即完成是否还会收到完成通知，由具体后端归一化，不能由 Core 猜测。

#### 4. Host-driven 路径

Web/宿主不必拥有 `pal_socket`。Transport Context 只要求发送、接收事件、关闭、能力和背压，不强制每个 Transport 有原生句柄；原生 UDP 后端才把 `pal_socket` 放入私有上下文。宿主事件进入 Core 的 progress/step，Core 返回建议的下一截止时间或发送额度。浏览器主线程不得阻塞等待，也不得固定间隔忙轮询。

具体 `pal_io_submit_*`、`pal_io_completion_*`、`p2p_step`、`p2p_next_deadline` 的参数尚未冻结；冻结的是上述语义和边界。新增接口不能改变普通 `p2p_send` 的复制合同。


## 7. NAL、NCM、ND：接入、配置、诊断分开

| 模块 | 允许做什么 | 不能假设什么 |
|---|---|---|
| NAL 网络接入 | 把用户明确接入的应用、设备数据与 SDK 消息对接 | 能观察连接就能读取、写回完整 IP 包 |
| NCM 网络配置 | 按明确授权管理本应用需要的地址、路由、DNS、MTU | 打开设备就有权改默认路由和全局 DNS |
| ND 网络诊断 | 查询本机状态、接口变化、冲突、统计 | 诊断组件可改业务包或决定会话授权 |

**接入选择**：应用直接使用 SDK 时三个模块都可不要。回环 UDP 提供数据报，回环 TCP 提供字节流，需由应用定义消息边界。系统回环网卡不自动等于用户态逐包读写接口。TUN 是三层 IP，TAP 是二层以太网。Linux TUN 视内核配置；Android VpnService 需宿主授权；macOS Network Extension 有签名和权限要求。Windows 的具体原生接入方案仍待验证，不能只凭观察到 SYN 宣称可以替代 TUN。

**新增适配器清单**：在 `nal/<os>/` 增加提供者；声明接入语义（消息、流、报文、IPv4、IPv6、以太网）、方向、MTU、对齐、头尾空间、可选批量和缓冲所有权；定义打开、就绪、读取、写入、关闭及授权失败行为。流不能冒充完整报文。若系统等待类型不同，宿主桥接事件，只有可复用的通用等待能力才进入 PAL。不同接入端必须协商相同业务语义或显式转换；以太网帧和 IP 报文不能直接互换。

**共存规则**：纯 SDK 默认不改任何系统网络配置。虚拟组网只管理本应用明确拥有的配置；先检查网段冲突，记录原值和本次改动，失败逆序回滚。退出恢复前检查当前值是否仍是本应用设置的值，不能覆盖用户或其他软件后续修改。测试并存、权限拒绝、异常退出后重启及重复关闭。

### 7.1 浏览器免安装客户端：特殊目标，提前验证两处边界

普通网页可复用可移植 C 状态机、编解码、消息 API 的一部分，编译到 WebAssembly，通过 JS 宿主对接浏览器网络能力。不是把原生 Socket、TUN 或系统路由搬进网页。浏览器不开放普通网页任意 UDP/TCP Socket，不能承诺与既有 UDP 客户端自动直连。

1. **驱动方式**：浏览器管理事件循环，宿主投递网络事件、时钟和发送额度变化，核心做有限步非阻塞推进，返回下一截止时间。建议原生 `poll` 包装同一推进逻辑和 PAL 等待；网页不在主线程阻塞等待，也不按固定间隔忙轮询。JS 异步调用不能无限保留可能因 Wasm 内存增长而失效的视图。
2. **传输能力**：WebRTC DataChannel 可做应用消息直连，需信令和对端兼容实现；非直连时可能依赖 TURN，不等于现有 Relay。WebTransport 面向支持它的服务器，可协商数据报或流；WebSocket 是可靠有序的消息连接，不能伪装成原生不可靠 UDP。后两者接原生网络通常需要兼容服务端或网关。声明消息大小、可靠性、顺序、缓冲上限、背压与安全边界，不能把浏览器已接收等同于远端送达。

最小验证：模拟宿主仅通过事件加定时器完成连接、收发、背压恢复和关闭；再选一条真实浏览器路由验证互通。若现有核心假定所有 Transport 必有 `pal_socket`，应在冻结前移除该假定。浏览器专用依赖留在宿主；原生 Tiny 构建无需 JS、WebRTC 或网关。若要求全端不带第三方库，优先浏览器内置 API 配合受支持的服务端；原生 WebRTC 对端的实现成本另行评估。

### 7.2 Web 客户端边界

浏览器版本是特殊 Transport/Host Adapter，不是把原生 UDP、TUN、IOCP 搬到浏览器。WASM 可复用 Packet 操作、状态机、Codec、部分 Session/控制协议；原生 PAL Socket 和系统网络配置不复用。

浏览器普通网页不能任意打开 UDP/TCP。WebRTC DataChannel、WebTransport、WebSocket 的可靠性、顺序和中继语义不同，必须声明并与对端/网关协商。WebRTC 可能使用浏览器自己的 ICE/TURN，不等同于本项目原生 UDP 打洞和 Relay。

为避免未来改动 Core，Transport 从现在起不假定必有 `pal_socket`，采用可选 native handle + send/receive/close/capabilities 的上下文。Web 通过宿主事件驱动有限步 `progress`，不阻塞核心；原生客户端继续使用 `poll`/readiness 或 completion。浏览器适配器和 JS/WASM 胶水是独立构建目标，Tiny 原生版本不链接它们。

这已经冻结为架构边界，不冻结具体浏览器 API、服务端网关协议或 WebRTC 互通实现。若要与现有原生 UDP 客户端直接互通，浏览器端必须有兼容的 WebRTC/数据报端点或受控网关，不能仅因为复用了 C 代码就声称可以直接打洞。


## 8. SDK 合同与事件循环

附录 A 有 26 个基础 SDK 函数。`p2p.h` 是普通应用的唯一必需头文件。不要将提案当作现有导出。ABI 主版本在高 16 位；调用者传入编译时常量 `P2P_ABI_V1`，不以运行时值冒充自身支持版本。不同 OS、CPU 和位数分别构建二进制。

1. `p2p_create` 或 `create_in` → `NEW`。调用者提供的连续 arena 必须保持到销毁；仅约束核心分配，不包含内核网络栈内存。
2. 在 `NEW` 配置 `setopt`、`add_bind`、`add_server`。布尔量用 0/1 的 `uint32_t`；身份和信任引用选项是 UTF-8 字节串，不含尾零，非私钥；服务器字符串以 NUL 结束。`has` 只说明本机构建能力，不说明对端支持。
3. `start` → `STARTING` → `STARTED` 事件与 `RUNNING` 状态。启动并不等于 RDV 已登录。异步启动失败报告 `ERROR` 后 `STOPPED`。
4. `poll(0)` 不等待；正数为最长毫秒；`-1` 等就绪、唤醒或内部期限。实际等待不超过最近截止时间。正常超时返回 OK。已有事件时不阻塞。每轮限制收发数量和耗时，繁忙时也必须服务控制定时器。
5. `next_event_v1` 按 FIFO 拉取；入参是缓冲容量，出参是实际长度。`AGAIN` 表示队列空；`SHORT_BUFFER` 返回所需长度及事件头，**保留队首**，换缓冲再取，不能一直用同一尺寸重试。路径查询 `count` 用记录个数而非字节数。
6. `connect` 成功只表示获得本地句柄；等待 `CONNECTED`。入站 `INCOMING` 需真正的应用授权后 `accept`，否则 `reject`，超时默认拒绝。`disconnect` 可取消未完成连接。`CLOSED` 出队后句柄失效。
7. `send` 的 channel 0 为默认，V1 flags 传 0。`AGAIN` 未入队，等 `WRITABLE` 后重试；`NO_PATH` 等恢复；过大则查询活动路径 `max_payload`。不承诺送达或顺序。`network_changed` 请求重检，不保证旧路径仍可用。
8. `stop` 可重复，继续驱动至 `STOPPED` 再 `destroy`。退出预算耗尽可直接销毁，此时不保证收到余下事件；不得让系统在途操作访问已释放内存。V1 不支持同实例重启。仅可选 `wakeup` 可跨线程，调用者管理命令队列并确保销毁前唤醒者退出。

**事件循环伪代码，不是可直接运行的程序：**

```text
初始化和配置，逐次检查错误；启动
直到收到 STOPPED：
    poll(应用剩余等待预算)；失败则记录并按退出策略处理
    在本轮预算内依次取事件：
        空队列 → 结束本轮
        缓冲不足 → 检查所需大小和上限；换缓冲重取，无法容纳则受控退出
        其他错误 → 按错误退出，不消费未初始化记录
        INCOMING → 按本地授权策略接受或拒绝
        CONNECTED / PATH_CHANGED → 更新界面，不重复创建会话
        DATA → 处理已交付的数据；不能长期阻塞引擎
        STOPPED → 立即结束循环，不再 poll
    若用户要求退出且尚未停止 → stop；设置退出截止时间
清理应用资源并销毁引擎
```

**扩展提案，不在快照中**：`p2p_query_interface` 按接口 ID 和 ABI 查询只读函数表；`p2p_buf_acquire`、`p2p_buf_data`、`p2p_buf_capacity`、`p2p_buf_set_length`、`p2p_buf_release`、`p2p_send_buf`、`p2p_next_event_buf_v1` 放在可选高级头中。需先约定表大小、生命周期、所有权、销毁、版本回退和取事件方式是否可混用。不得改变普通 API 的复制语义。

## 9. 插件与编译裁剪

插件首先是可替换实现，不等于 DLL。静态注册优先；Tiny 可直接绑定唯一实现，Full 可在建连时选择函数表。只读描述可全局共享，可变状态按 Engine、Session、Path 或 Channel 分配，不能用全局“当前会话”。

| 扩展点 | 输入 → 输出 | 不越界 |
|---|---|---|
| Candidate Provider | 地址和绑定 → 候选 | 不决定会话成功 |
| Traversal Strategy | 兼容候选 → 路径检查结果 | 不直接改 Session |
| Path Selector | 可用路径与策略 → 当前选择 | 不逐包重选 |
| Transport | 完整报文 ↔ 底层传输 | 流分帧在适配器内解决 |
| Codec | 业务消息 ↔ 约定格式 | 不接管 Socket，不改变认证顺序 |
| Security | 已授权配置 → 受保护会话 | 使用成熟安全实现，不自创算法 |
| RDV / Relay | 协调信息 / 授权的中转资源 | 不解析内部业务内容 |
| Observer | 只读计数和状态 → 诊断 | 不改包、不阻塞 |

自定义业务头只在双方同意的 Codec 中定义。真正的 HTTP、TLS、DNS、RTP 等有各自完整语义，不视为可随意拼接的固定包头。禁止用底层 `sendto` 前的全局钩子篡改所有消息。不同阶段不可任意重排，特别是认证、解码、交付的先后关系。

扩展步骤：先写输入、输出、错误、最大开销及生命周期；再增加实现、静态注册和构建选择；需要对端理解才分配协议 ID 并协商；补禁用构建、旧节点及失败测试。动态插件是可选后续功能，发布前必须明确来源信任、ABI、在途引用和卸载规则。

| 项目 | Tiny | Standard | Full |
|---|---|---|---|
| 运行环境 | 旧路由、受限设备 | 普通客户端 | PC、高吞吐设备 |
| 基线 | IPv4 UDP、固定上限、单线程 | 按需 IPv6/中转 | 多后端、可选批量 |
| 后端 | 静态绑定，按源文件裁剪 | 静态注册 | 可选运行时选择 |
| 内存 | 固定池或外部 arena | 有界可配置 | 有界多队列需实测 |
| 可选项 | DNS、详细日志、额外 Codec、NAL 可去掉 | 按需启用 | 高级诊断、设备、插件 |

所有档位都必须满足相同的生产安全底线。最小构建可不含公网安全功能，但只能用于隔离验证或满足另行评审的受保护部署，不得作为明文公网组网版发布。裁剪的是实现文件，不是已发布的基础符号；缺失功能返回 `P2P_UNSUPPORTED`，不得报告假成功。

## 10. 协议和版本兼容规则

| 合同 | 双方 | 何时才需要改 |
|---|---|---|
| SDK ABI | 应用 ↔ 库 | 公共符号、参数、布局或调用语义改变 |
| Plugin ABI | 扩展 ↔ 核心 | 已公开插件函数表或生命周期改变 |
| RDV | 客户端 ↔ 协调服务器 | 注册、授权、会话协调或信息交换规则改变 |
| Relay | 客户端 ↔ 中转服务器 | 资源分配、续期、授权、外层帧改变 |
| Wire / Codec | 对端 ↔ 对端 | 数据帧或业务格式需要双方理解 |
| Security Profile | 通信双方 | 安全能力与认证规则改变，单独评审 |

软件发行号不等于以上任何版本。普通修复和内部性能优化不应提升协议主版本。发布后保留函数符号、调用约定、错误含义和编号。`_v1` 固定记录不追加字段，尤其不可改变数组步长；新布局另加 `_v2`。函数表只有预先带 `struct_size` 且先检查可用长度，才可在尾部追加可选项。

**线格式原则，非最终逐字节协议**：控制帧使用明确长度和版本，可选字段采用 TLV（类型、长度、值）；数据帧按协商的紧凑格式处理。规定整数网络序、长度单位、上限、重复规则、关键字段和未知字段行为。未知可选项跳过；未知必需项、非法长度、重复单值项拒绝。先验边界再读取。不得回收旧编号。不要直接实现聊天中早期示例的固定头，正式上线前必须有独立字节表和正反测试向量。

- RDV 处理节点授权、协调与有界扩展交换，不要求理解每个新连接算法。协调服务和对端安全握手不是同一件事。
- Relay 只处理授权会话的外层资源和转发，对端业务报文保持独立。设有效期、配额和撤销机制；不能转发到未经授权的任意目标。
- 本地 `sid`、Node ID、路径句柄、网络连接标识、事务号分别使用；没有一个标识符本身能证明身份。能力选择必须受认证保护。认证失败不能交付业务数据，切换路径不得重置安全序号或重放状态。
- 新旧对端只使用共同支持且满足安全策略的能力。无共同必需能力时明确失败，不能假装兼容。新业务 Codec 一般不要求升级 RDV/Relay，前提是外层长度、授权和传输合同仍满足。

## 11. 三个修改示例

**例一：批量发送提速。** 先测单包后端。只在平台后端新增批量能力并在初始化时选择；不支持时沿用单包函数。测试部分提交、AGAIN、单包错误、队列耗尽及控制定时器延迟。对比相同安全配置下的有效 PPS、P99、CPU 和丢包。如果只在大批量下变快但心跳超时，不能作为默认值。

**例二：增加新的业务格式。** 新增 Codec，声明最大头尾空间、是否能原地处理与最大负载，分配未使用的格式 ID。旧对端不支持时只选双方已允许的旧格式；该格式是必需能力时则明确失败。保留旧格式测试向量。不要改 `pal_udp_send`、`p2p_send` 或 Relay 外层。

**例三：更换本机接入设备。** 首先写清“提供的是字节流、数据报还是 IP 包”。只在 NAL 实现适配和必要的宿主桥接；涉及系统配置时单独申请 NCM 权限。测试未授权、设备消失、MTU 变化、缓冲归还和退出恢复。纯 SDK 关闭 NAL 后仍能独立构建和通信。

## 12. 回归验证和性能验收

### 修复与发布检查表

- [ ] 修复有可重现输入或状态序列，能说明修复前失败、修复后通过；附测试或未运行原因。
- [ ] 至少检查 Tiny 与含目标模块的构建；禁用新模块仍能链接。平台修改必须覆盖真实目标，不能只测开发机。
- [ ] 包边界：0、恰好容纳、多 1 字节、截断、前后空间不足、非法字段、未对齐输入、大小端。
- [ ] 资源：池耗尽、队列满、外借用尽、部分发送、取消、关闭后迟到事件、重复启停请求。计数最终回到基线。
- [ ] 路径：直连、授权中转、切换、断网恢复、协调服务断开、超时失败；未认证数据绝不交付，正常关闭事件不重复。
- [ ] ABI：检查导出符号、调用约定、结构尺寸和字段偏移。协议改动保留历史二进制样本，做旧↔新、新↔旧、旧↔旧、新↔新以及旧 RDV/Relay 的适用组合。
- [ ] 网络设备改动验证宿主授权、共存、异常退出与配置恢复；未使用 NAL 时不要求设备权限。
- [ ] 未测试的平台、未完成的实现和仅推测的性能收益明确标记，不能写成通过。

### 性能怎么测

先用同一机器的原生 UDP 建基线，再逐项加入 Packet Pool、会话分发、选定 Codec、安全保护、设备接入、中转。用同一文件或命令保存构建参数、驱动、内核、CPU、MTU、包长、并发数、目标速率、收发方向、安全和路径模式。不同安全配置的测试只用于分析成本，不能作为同条件提速证据。

建议包长 64、128、256、512、1024、1200、1400 字节；超过当前有效上限则记录“超限”，不静默分片。先预热，再在相同条件下重复至少 3 轮，报告中位数与波动。目标设备至少包括一台资源受限设备和一台现代 PC；只有开发机结果时限制结论范围。

| 构建/设备/场景 | 包长 | 接收端有效 PPS / Mbps | CPU | P99 延迟 | 丢包率 | 峰值内存 | 堆分配/包 | 整包复制字节/包 | 系统调用/包 |
|---|---:|---|---|---|---|---|---|---|---|
| 修改前 | 待填 | — | — | — | — | — | — | — | — |
| 修改后 | 待填 | — | — | — | — | — | — | — | — |

Tiny 稳态独占缓冲路径目标：每包新增堆分配 0、每包新增线程切换 0、不因分层引入整包复制。单独统计普通 SDK 合同要求的复制和设备后端不可避免的复制。用接收端有效数据计算吞吐，不能拿入队速度当送达速度。**尚无实测性能或体积承诺。** 每次优化在测试前写明可接受的延迟、丢包、内存和性能回退预算，未给预算时报告差异，不自行声称达标。

## 13. 迭代批次与交接模板

当前进度见[交接](IMPLEMENTATION_STATUS.md)。S4/P0 的[双进程回环和多 Peer](process_loopback.md)只验证本机夹具；S4.4 [双机前置条件](acceptance.md)未满足。以下为交付顺序，不代表各批次已经完成。

1. **P0 最小骨架与本机回归**：C99、Makefile、PAL、单线程事件循环、定时器、固定池、模拟时钟和可控传输测试。保留对称帧、分流、换路、背压、进程回收与裁剪回归。
2. **P1 受控验证**：先将通用 IPv4 UDP 数据面下沉到库内，隔离测试协议、进程和同步逻辑；对照持续负载下纯 UDP 与库路径的差值。再接授权测试节点、最小 RDV、候选交换与连通性结果，成功与失败均需验证。
3. **P2 生产前门槛**：身份认证、安全会话、授权中转、切换、资源限制、正式协议字节表和互通样本。未完成前不部署公网服务，不冻结 V1。
4. **P3 按需扩展**：IPv6、TCP、NAL、额外平台和高级 Buffer API 各自独立交付。先测量再决定批量、并行、动态插件或无 libc 是否值得。

### 可直接给 AI 的任务单

```text
任务：只处理【具体问题】。目标平台 / 构建档位：【填写】。
先读 ARCHITECTURE.md 第 1、2 节；按修改导航只读相关章节和源文件。
允许改：【模块、测试】。必须保持：【调用语义、协议、资源预算】。
复现或基线：【输入、命令、期望、实测】。验收：【正确性、性能、资源阈值】。
先列出根因或待验证假设，再做最小改动。不要顺便改目录、重命名、换依赖或重写框架。
未找到接口实现时，区分“声明”“提案”“实现”；不要假定提案已经存在。
若必须突破 R01～R11，停止该部分并提交变更说明，不暗改公共合同。
最终回答：改了哪些文件、为什么、如何验证、数据前后差异、未验证项、如何回滚。
```

### 需要改框架时的单独决策记录

```text
变更编号 / 负责人 / 日期：
现有合同哪里无法满足？最小复现或测量证据：
不改合同的替代方案及为何不适用：
影响：SDK / Plugin / RDV / Relay / Wire / Security / 内存 / 平台
新增编号、旧版行为、失败语义、降级或拒绝条件：
迁移顺序、双版本互通测试、回滚条件及步骤：
审批状态、文档与测试更新位置：
```

---

## 附录：V1.3 初步合同独立文件

- [`packet_contract_v1.md`](packet_contract_v1.md)：Packet View、Pool Ref、Storage、Pool、所有权、Fast Path 和低延迟。
- [`io_contract_v1.md`](io_contract_v1.md)：Readiness、Completion、Host-driven，以及 IOCP/APC 的完成合同。
- [`web_boundary_v1.md`](web_boundary_v1.md)：WebAssembly 和浏览器 Transport 边界。

这些文件是本总文档的可单独投喂版本，内容若冲突以总文档和后续正式头文件为准。

## 附录 A：C99 声明快照（评审用）

摘自上一版 `p2p-design/include/p2p.h` 和 `p2p-design/internal/pal.h`。当前以真实仓库头文件为准；这两个代码块是历史快照，不是额外一份需要手动同步的实现。外部发布前若正文、头文件、测试不一致，先登记差异并评审。完整文档过长时，AI 可搜索相应函数名定位，不必把整个附录放进上下文。

### A.1 普通 SDK：p2p.h

```c
#ifndef P2P_SDK_H
#define P2P_SDK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef P2P_API
# if defined(_WIN32) && defined(P2P_BUILD_DLL)
#  define P2P_API __declspec(dllexport)
# elif defined(_WIN32) && defined(P2P_USE_DLL)
#  define P2P_API __declspec(dllimport)
# else
#  define P2P_API
# endif
#endif
#if defined(_WIN32)
# define P2P_CALL __cdecl
#else
# define P2P_CALL
#endif
#define P2P_ABI_V1 0x00010000u
#define P2P_WAIT_FOREVER (-1)
typedef struct p2p_engine p2p_t;
typedef uint64_t p2p_sid; /* local handle, zero invalid */
typedef uint64_t p2p_path_id;
typedef int32_t p2p_rc;
enum {
 P2P_OK=0, P2P_AGAIN=-1, P2P_INVALID=-2, P2P_NOMEM=-3,
 P2P_UNSUPPORTED=-4, P2P_STATE=-5, P2P_TIMEOUT=-6, P2P_NOT_FOUND=-7,
 P2P_AUTH=-8, P2P_DENIED=-9, P2P_NO_PATH=-10, P2P_TOO_LARGE=-11,
 P2P_SHORT_BUFFER=-12, P2P_IO=-13, P2P_ABI_MISMATCH=-14,
 P2P_CLOSED=-15, P2P_LIMIT=-16, P2P_CANCELLED=-17, P2P_PROTOCOL=-18
};
enum { P2P_IP4=4, P2P_IP6=6 };
typedef struct {
 uint8_t family, reserved; uint16_t port; /* host order */
 uint32_t scope_id; uint8_t ip[16]; /* network bytes; IPv4 in first 4 */
} p2p_endpoint_v1;
typedef struct { uint8_t bytes[32]; } p2p_node_v1; /* opaque ID, not proof of identity */
enum { P2P_UDP=1, P2P_TCP=2 };
enum { P2P_RDV=1, P2P_RELAY=2, P2P_STUN=3 };
enum { P2P_DIRECT_ONLY=0, P2P_AUTO=1, P2P_RELAY_ONLY=2 };
enum { P2P_DIRECT=1, P2P_RELAYED=2 };
enum { P2P_NEW=1, P2P_STARTING=2, P2P_RUNNING=3, P2P_STOPPING=4, P2P_STOPPED=5 };
enum { P2P_PENDING=1, P2P_CONNECTING=2, P2P_CONNECTED=3,
       P2P_RECOVERING=4, P2P_ENDED=5 };
/* All options below use uint32_t, except UTF-8 opaque provider references. */
enum {
 P2P_OPT_MAX_SESSIONS=0x01, P2P_OPT_QUEUE_BYTES=0x02,
 P2P_OPT_IDENTITY_REF=0x03, P2P_OPT_TRUST_REF=0x04,
 P2P_OPT_IPV4=0x101, P2P_OPT_IPV6=0x102, P2P_OPT_UDP=0x103, P2P_OPT_TCP=0x104,
 P2P_OPT_CONNECT_MS=0x201, P2P_OPT_RELAY_MODE=0x301,
 P2P_OPT_STRATEGY=0x401, P2P_OPT_SECURITY_PROFILE=0x501,
 P2P_OPT_CODEC=0x601, P2P_OPT_LOG_LEVEL=0x801
};
enum { P2P_FEATURE_UDP4=1, P2P_FEATURE_UDP6=2, P2P_FEATURE_TCP4=3,
       P2P_FEATURE_TCP6=4, P2P_FEATURE_RELAY=5, P2P_FEATURE_DNS=6,
       P2P_FEATURE_WAKE=7, P2P_FEATURE_ARENA=8 };
enum {
 P2P_EV_STARTED=1, P2P_EV_STOPPED=2, P2P_EV_ERROR=3,
 P2P_EV_RDV_UP=0x101, P2P_EV_RDV_DOWN=0x102,
 P2P_EV_INCOMING=0x201, P2P_EV_CONNECTED=0x202,
 P2P_EV_RECOVERING=0x203, P2P_EV_CLOSED=0x204,
 P2P_EV_PATH_CHANGED=0x301, P2P_EV_DATA=0x401, P2P_EV_WRITABLE=0x402
};
/* Fixed v1 records; never append to an array element in place. */
typedef struct {
 p2p_sid session; p2p_path_id path;
 uint32_t type, channel; int32_t status; uint32_t payload_bytes;
 p2p_node_v1 peer;
} p2p_event_v1;
typedef struct {
 p2p_path_id id; uint32_t kind, transport, state_flags, max_payload;
 uint32_t rtt_us, loss_ppm; p2p_endpoint_v1 local, remote;
} p2p_path_v1;
enum { P2P_PATH_ACTIVE=1, P2P_PATH_AVAILABLE=2 };
typedef struct {
 uint64_t tx_bytes, rx_bytes, tx_packets, rx_packets, dropped_packets;
 uint32_t queued_bytes, reserved;
} p2p_stats_v1;
/* Library metadata and lifetime */
P2P_API uint32_t P2P_CALL p2p_abi_version(void);
P2P_API const char * P2P_CALL p2p_strerror(p2p_rc code);
P2P_API p2p_rc P2P_CALL p2p_create(uint32_t abi, p2p_t **out);
P2P_API p2p_rc P2P_CALL p2p_create_in(uint32_t abi, void *arena, uint32_t bytes, p2p_t **out);
P2P_API void P2P_CALL p2p_destroy(p2p_t *ctx);
P2P_API p2p_rc P2P_CALL p2p_has(p2p_t *ctx, uint32_t feature, uint32_t *yes);
P2P_API p2p_rc P2P_CALL p2p_setopt(p2p_t *ctx, uint32_t key, const void *value, uint32_t bytes);
P2P_API p2p_rc P2P_CALL p2p_getopt(p2p_t *ctx, uint32_t key, void *value, uint32_t *bytes);
/* Before start: repeat to configure multiple binds / servers. */
P2P_API p2p_rc P2P_CALL p2p_add_bind(p2p_t *ctx, uint32_t transport, const p2p_endpoint_v1 *local);
P2P_API p2p_rc P2P_CALL p2p_add_server(p2p_t *ctx, uint32_t role, uint32_t transport,
 const char *host, uint16_t port, const char *trust_ref);
P2P_API p2p_rc P2P_CALL p2p_local_node(p2p_t *ctx, p2p_node_v1 *out);
P2P_API p2p_rc P2P_CALL p2p_start(p2p_t *ctx);
P2P_API p2p_rc P2P_CALL p2p_state(p2p_t *ctx, uint32_t *state);
P2P_API p2p_rc P2P_CALL p2p_poll(p2p_t *ctx, int32_t timeout_ms);
P2P_API p2p_rc P2P_CALL p2p_next_event_v1(p2p_t *ctx, p2p_event_v1 *out, void *payload, uint32_t *bytes);
P2P_API p2p_rc P2P_CALL p2p_wakeup(p2p_t *ctx);
P2P_API p2p_rc P2P_CALL p2p_network_changed(p2p_t *ctx);
P2P_API p2p_rc P2P_CALL p2p_stop(p2p_t *ctx);
/* One connect -> one local session handle; incoming sessions require acceptance. */
P2P_API p2p_rc P2P_CALL p2p_connect(p2p_t *ctx, const p2p_node_v1 *peer, p2p_sid *session);
P2P_API p2p_rc P2P_CALL p2p_accept(p2p_t *ctx, p2p_sid session);
P2P_API p2p_rc P2P_CALL p2p_reject(p2p_t *ctx, p2p_sid session, uint32_t reason);
P2P_API p2p_rc P2P_CALL p2p_disconnect(p2p_t *ctx, p2p_sid session, uint32_t reason);
P2P_API p2p_rc P2P_CALL p2p_session_state(p2p_t *ctx, p2p_sid session, uint32_t *state);
P2P_API p2p_rc P2P_CALL p2p_send(p2p_t *ctx, p2p_sid session, uint32_t channel,
 const void *payload, uint32_t bytes, uint32_t flags);
P2P_API p2p_rc P2P_CALL p2p_paths_v1(p2p_t *ctx, p2p_sid session, p2p_path_v1 *out, uint32_t *count);
P2P_API p2p_rc P2P_CALL p2p_stats_get_v1(p2p_t *ctx, p2p_sid session, p2p_stats_v1 *out);
#ifdef __cplusplus
}
#endif
#endif

```

### A.2 内部 PAL：pal.h

```c
#ifndef P2P_PAL_H
#define P2P_PAL_H
#include "p2p.h"
/* Private, compile-time linkage. No OS headers in core. */
typedef struct pal_env pal_env;
typedef struct pal_waitset pal_waitset;
typedef uintptr_t pal_socket;
#define PAL_INVALID_SOCKET ((pal_socket)~(uintptr_t)0)
typedef p2p_endpoint_v1 pal_addr;
typedef int32_t pal_rc; /* P2P_* or private values below */
enum { PAL_INTR=-101, PAL_PENDING=-102, PAL_UNREACHABLE=-103,
       PAL_ADDR_IN_USE=-104, PAL_TRUNCATED=-105, PAL_RESET=-106 };
enum { PAL_READ=1, PAL_WRITE=2, PAL_ERROR=4, PAL_HUP=8 };
typedef struct { uint64_t token; uint32_t events; uint32_t reserved; } pal_event;
/* Environment may use caller storage. NULL,0 requests platform allocation. */
pal_rc pal_init(void *arena, uint32_t bytes, pal_env **out);
void pal_fini(pal_env *e);
int32_t pal_native_error(pal_env *e);
void *pal_alloc(pal_env *e, uint32_t bytes, uint32_t alignment);
void pal_free(pal_env *e, void *ptr);
pal_rc pal_monotonic_ms(pal_env *e, uint64_t *out);
pal_rc pal_random(pal_env *e, void *out, uint32_t bytes);
void pal_wipe(void *ptr, uint32_t bytes);
/* Socket open returns a nonblocking, non-inheritable socket. */
pal_rc pal_open(pal_env *e, uint32_t family, uint32_t transport, pal_socket *out);
pal_rc pal_bind(pal_env *e, pal_socket s, const pal_addr *addr);
pal_rc pal_local(pal_env *e, pal_socket s, pal_addr *addr);
pal_rc pal_close(pal_env *e, pal_socket s);
enum { PAL_RXBUF=1, PAL_TXBUF=2, PAL_V6ONLY=3, PAL_NODELAY=4, PAL_KEEPALIVE=5 };
pal_rc pal_set_int(pal_env *e, pal_socket s, uint32_t key, uint32_t value);
pal_rc pal_get_int(pal_env *e, pal_socket s, uint32_t key, uint32_t *value);
pal_rc pal_udp_send(pal_env *e, pal_socket s, const pal_addr *dst, const void *buf, uint32_t len);
pal_rc pal_udp_recv(pal_env *e, pal_socket s, pal_addr *src, void *buf, uint32_t cap, uint32_t *n);
/* Level-triggered; token is owned by core and contains a generation number. */
pal_rc pal_wait_create(pal_env *e, uint32_t limit, pal_waitset **out);
pal_rc pal_watch_add(pal_waitset *w, pal_socket s, uint32_t mask, uint64_t token);
pal_rc pal_watch_mod(pal_waitset *w, pal_socket s, uint32_t mask, uint64_t token);
pal_rc pal_watch_del(pal_waitset *w, pal_socket s);
pal_rc pal_wait(pal_waitset *w, pal_event *out, uint32_t cap, int32_t timeout_ms, uint32_t *n);
void pal_wait_destroy(pal_waitset *w);
/* Optional: provide unsupported stubs when disabled. */
pal_rc pal_wake(pal_waitset *w);
pal_rc pal_wall_seconds(pal_env *e, int64_t *unix_seconds);
pal_rc pal_prepare_socket(pal_env *e, pal_socket s, uint32_t interface_id);
typedef struct { pal_addr addr; uint32_t index, prefix_bits, mtu, flags; } pal_interface;
pal_rc pal_interfaces(pal_env *e, pal_interface *out, uint32_t *count);
/* Resolver uses the same waitset. On readiness call result; cancel before wait_destroy. */
pal_rc pal_resolve_start(pal_env *e, pal_waitset *w, const char *host, uint32_t family, uint64_t token);
pal_rc pal_resolve_result(pal_env *e, uint64_t token, pal_addr *out, uint32_t *count);
pal_rc pal_resolve_cancel(pal_env *e, uint64_t token);
/* TCP: asynchronous connect, stream reads and partial writes. */
pal_rc pal_connect(pal_env *e, pal_socket s, const pal_addr *dst);
pal_rc pal_connect_result(pal_env *e, pal_socket s);
pal_rc pal_peer(pal_env *e, pal_socket s, pal_addr *addr);
pal_rc pal_listen(pal_env *e, pal_socket s, uint32_t backlog);
pal_rc pal_accept(pal_env *e, pal_socket s, pal_socket *out, pal_addr *peer);
pal_rc pal_read(pal_env *e, pal_socket s, void *buf, uint32_t cap, uint32_t *n);
pal_rc pal_write(pal_env *e, pal_socket s, const void *buf, uint32_t len, uint32_t *n);
pal_rc pal_shutdown_write(pal_env *e, pal_socket s);
#endif
```

## 附录 B：未定事项，不得由一次普通修复擅自决定

| 事项 | 决策前需要的证据 |
|---|---|
| Windows 回环接入究竟是本机应用 Socket、虚拟适配器还是其他公开接口 | 用户现有实现的输入输出、权限、帧类型和等待方式 |
| Tiny 的实际 Flash、RAM、队列、会话与性能预算 | 目标芯片、工具链、内核、真实负载与测量报告 |
| Buffer ABI、外借超时、销毁、跨事件接口混用 | 所有权测试、异步完成及停机回收设计 |
| 正式线格式、字段编号、安全协议与身份引用 | 版本化规范、成熟实现、授权模型与互通测试向量 |
| 是否使用无 libc、动态插件、多工作线程 | 与简单后端的体积、延迟、吞吐、维护成本对比 |

**维护准则**：新增平台优先换 PAL，新增业务入口优先换 NAL，新增报文格式优先换 Codec，改善持续收发优先测数据面。只有现有边界确实表达不了需求时才调整架构。
