# Packet 数据面初步合同 V1

状态：架构初步建议，不是已发布 SDK ABI。目标是先固定数据面最容易被所有模块依赖的边界，后续实现可以优化，但不能静默改变语义。

## 1. 六条原则

1. 描述符只描述数据，不承担 Session、Socket、所有权、重传、日志或平台对象。
2. 固定池的队列使用小引用；数据处理时再解析为 View，避免每个队列项携带完整上下文。
3. Tiny 稳态路径不逐包堆分配、不逐包释放、不复制整包、不为未启用功能保存字段。
4. 同步、批量、完成式 I/O 共享同一所有权语义，但不强行使用同一底层函数签名。
5. 所有异步引用都以租约或池槽位存活；收到最终完成前不可复用存储。
6. 新元数据放到按需 sidecar 或专用 Request/Provider，不向基础 Packet 无限追加字段。

## 2. 两种固定表达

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

## 3. Storage 与 Pool

- Tiny：创建时一次性分配固定 slab，按 `stride` 切成槽；池保存 `base/stride/count/headroom/tailroom`，Packet View 不重复保存这些值。
- 普通 MTU 可先评估 2048 字节槽位；实际槽位应按 `max_payload + 头空间 + 尾空间 + 对齐余量` 计算，不能把 2048 写成所有路径的协议上限。
- 需要多种大小时预创建 2～3 个固定 class，不运行中 realloc、搬移或压缩。Full 可按上限启用 class，但不做无限增长。
- 空闲环、接收就绪环、发送等待环、完成等待环使用 `p2p_packet_ref_v1` 或等价紧凑项，不存链表节点和平台对象。
- 控制面至少保留一组控制 Packet，数据面耗尽不能阻止关闭、心跳、错误和路径恢复。
- 外部设备/应用内存不强塞进固定池。使用有界 lease sidecar，sidecar 保存外部 owner、释放方法和上下文；只有外部存储才付出这项成本。
- 描述符与 storage 逻辑分离，但 Tiny 可以将 descriptor 和 slab 一起预分配；逻辑分离不等于每包两次 malloc。

### 固定池 V1 的代数与重置

当前实现的 `token` 高 16 位为槽位 generation，低 16 位为从 1 开始的槽号，两者均不能为 0。每槽从 1 开始，仅成功归还时递增，65535 的下一代合法回绕到 1。空闲或代数不匹配的引用会被拒绝；同槽归还 65535 次后可能重发完全相同的 token，不能靠 generation 永久识别旧副本。不同池也可能发出相同 token。

队列绑定原池，入队转移唯一归还责任，复制 Ref 不会延长生命周期。持有期间不得提前归还；完成后归还一次，所有旧 Ref、View 和数据指针立即失效，不得留到代数复用。重新初始化会把代数直接置 1，不检查未归还项；重置或销毁前必须停止新提交，排空队列、等待在途 I/O（包括取消的最终回调）结束、收回全部借用并丢弃旧引用。原池及其外部数组必须一直有效到此时。

## 4. 所有权状态

状态是生命周期合同，不要求每个 Packet 保存一个状态字段：

```text
FREE → RX_IN_FLIGHT → RX_READY → APP_BORROWED → FREE
FREE → TX_OWNED → TX_PENDING → TX_DONE → FREE
FREE → RELIABLE_HELD ────────────→ FREE
```

同一时刻只有一个释放责任者。同步 `DONE` 之后 PAL 不再引用存储；`PENDING` 表示已受理且仍引用；`AGAIN/REJECTED` 表示未受理，提交者仍负责；最终错误或取消完成后恰好归还一次。应用借用接收 Packet 时不能提交发送或跨越销毁持有。

可靠传输如将同一线上的 Packet 保留用于重传，保留的是同一个 storage lease 和 sidecar 元数据，不能再次复制完整 payload；若安全协议要求重传相同密文，直接重发已完成的线包，不重新消耗序列号。可靠层的 seq、deadline、重传次数不进入基础 Packet。

## 5. Fast Path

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

## 6. 低延迟与吞吐

队列按包数、字节数和最长等待时间设上限；不以无限缓存换吞吐。拥塞控制、pacing、背压是传输效率的一部分，可以在 Transport/Flow 状态中实现，不必形成每包通用层。可靠重传仍是可选语义，不默认给普通数据添加 ACK 和复制。

在可立即提交时走 direct path；不能提交时才进入有界队列。数据面必须保留控制预算，满载时控制定时器不能饿死。统计至少分开“应用提交”“系统消费”“对端确认”，避免把本地入队速度当作网络送达速度。
