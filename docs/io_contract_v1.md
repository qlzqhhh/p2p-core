# PAL I/O 执行模型初步合同 V1

## 1. 三种执行后端

这三个不是互相叠加的业务层，而是 PAL/Transport 的三种驱动方式：

| 执行后端 | 例子 | 核心特点 |
|---|---|---|
| Readiness | Linux epoll/poll、macOS kqueue、Windows select/WSAPoll | 就绪后调用同步非阻塞收发；适合 Tiny 基线 |
| Completion | Windows IOCP、Winsock Overlapped/APC、Linux io_uring | 提交后由完成事件收尾；Packet 需保持租约 |
| Host-driven | 浏览器 JS/WASM、GUI、游戏引擎、宿主事件循环 | 宿主投递事件和时间，核心做有限步推进 |

Vector I/O、batch I/O、registered buffer 是可正交启用的能力，不另外制造第四种事件模型。

## 2. 保留的基础路径

现有 `pal_udp_send/recv` 保持同步非阻塞语义：成功返回时，PAL 不再引用调用者的 buffer；`AGAIN` 表示没有受理；错误不产生隐藏的完成事件。Linux epoll 和 Windows WSAPoll 可以直接复用该路径，Tiny 不分配 I/O Request Pool。

## 3. 可选 Completion 路径

异步提交的统一语义为 `DONE`、`PENDING`、`AGAIN/REJECTED`、最终 `ERROR/CANCELLED`。已受理的操作必须恰好得到一个终态；取消请求不等于取消完成。Request 从有界 Request Pool 获取，单独持有 packet lease、操作 ID、代数、方向和平台私有对象。不能把 `OVERLAPPED`、APC 回调状态或 io_uring SQE 放入公共 Packet。

IOCP 由完成端口回收；APC 完成例程受发起线程和 alertable wait 约束，后端必须维护线程归属，不在 APC 回调中重入用户逻辑。IOCP/APC 不是“结构体字段”，而是同一完成合同的两种 Windows 后端。同步立即完成是否还会收到完成通知，由具体后端归一化，不能由 Core 猜测。

## 4. Host-driven 路径

Web/宿主不必拥有 `pal_socket`。Transport Context 只要求发送、接收事件、关闭、能力和背压，不强制每个 Transport 有原生句柄；原生 UDP 后端才把 `pal_socket` 放入私有上下文。宿主事件进入 Core 的 progress/step，Core 返回建议的下一截止时间或发送额度。浏览器主线程不得阻塞等待，也不得固定间隔忙轮询。

具体 `pal_io_submit_*`、`pal_io_completion_*`、`p2p_step`、`p2p_next_deadline` 的参数尚未冻结；冻结的是上述语义和边界。新增接口不能改变普通 `p2p_send` 的复制合同。
