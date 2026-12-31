# P2P Core 0.1

C99 可裁剪静态库。Linux 上可驱动 Engine 生命周期、等待和事件队列。启用 core 和 path 时，库内的会话适配器可将选路、恢复和关闭事件提交给 Engine。S4/P0 已在本机验证 IPv4 UDP 双进程双向回显、换路和单 socket 多 Peer 分流；P1 已将 [Peer 表](data/peer_table.c)和 [UDP 回环端点](data/udp_endpoint.c)移入库内，[对称帧与节点编排](docs/process_loopback.md)仍在 tests 内，内存 RDV 独立。**没有公开建连或发送接口，也没有可部署的认证、穿透或中转服务。**

- [实现状态与下一轮任务](docs/IMPLEMENTATION_STATUS.md) · [文档索引](docs/README.md) · [架构评审稿 v1.3](docs/ARCHITECTURE.md)
- [原始备份 `backup/v0.1-original`](https://github.com/qlzqhhh/p2p-core/tree/backup/v0.1-original) · [提交 `2547b604aa23a1abd9d25c1e565c72f6d91915c9`](https://github.com/qlzqhhh/p2p-core/commit/2547b604aa23a1abd9d25c1e565c72f6d91915c9)

## 从源码根目录开始

完整验收需要允许 IPv4 回环的 Linux、POSIX shell、GNU Make、GNU binutils（链接器支持 `--wrap`）、GCC 和 Clang。即便用 GCC 构建，`verify` 也需要 Clang。若不在 PATH，先设置 `export CLANG=/path/to/clang`。

```sh
make clean
make modules BUILD_PROFILE=standard
CC=gcc sh tests/acceptance.sh standard
```

Standard 的 08、13–15、`session-engine`、`dual-loopback` 和 `process-{frame,node,loopback}` 九组均应 PASS；默认 Tiny 只运行其中的 08。另查 `work/results/phase12/udp_endpoint.txt`：Standard 应 PASS，默认 Tiny 应 SKIP。见[构建开关](docs/build_profiles.md)与[验收命令](docs/acceptance.md)。Linux x86_64 Tiny Engine 为 10296 B，含等待后端固定堆为 10416 B；Standard/Full 为 34264/34648 B。完整资源边界与基准结果见[交接](docs/IMPLEMENTATION_STATUS.md)。本机验收矩阵 **8/8 通过**。已核实的远端 CI：[S4 b37f606 · 52902166537](https://github.com/qlzqhhh/p2p-core/actions/runs/52902166537)、[P1-A eeda121 · 52904181433](https://github.com/qlzqhhh/p2p-core/actions/runs/52904181433) 均成功；本轮改动尚待提交后远端验证。

**S4.4 双机未测**：没有获授权的双机隔离环境。下一步让内部路由可配置每代发送尝试预算；当前固定为 65,535 次。

| 命令 | 用途 |
|---|---|
| `make` | 编译布局断言，归档选中源码到 `work/build/libp2p-core.a` |
| `make check` 或 `make test` | 按依赖运行本机测试；查看 `work/phase*/test.txt`、`work/{session-engine,dual-loopback,process-*}/test.txt` 和 `work/results/phase12/udp.txt` 的 PASS/SKIP |
| `make verify` | 另做 11 个目标的 Clang 前端检查、历史结果比对及构建/安装隔离检查；不做跨平台链接或运行 |
| `make bench-packet-pool` | [05b 扫描与可选 FIFO 的成本对照](docs/packet_pool_benchmark.md) |
| `make bench`、`make BUILD_PROFILE=standard bench-layers` | 独立 UDP 基准及[分层回环 B0–B6](docs/layer_benchmark.md)，需 Python 3；不属于验收门槛 |
| `make BUILD_PROFILE=standard bench-process` | [B7/B8 短时请求回显](docs/process_benchmark.md)，需 GNU timeout；非持续吞吐或双机验收 |
| `make BUILD_PROFILE=standard bench-window` | [单 socket 多会话持续窗口](docs/window_benchmark.md)，单线程 IPv4 回环，需 GNU timeout |

`work/` 是未纳入版本管理的生成目录。切换编译器或参数前先保存所需报告，再 `make clean`。

## 可调用的接口

以 [include/p2p.h](include/p2p.h) 为准。单线程持有实例，`p2p_create(P2P_ABI_V1, &ctx)` 成功后处于 NEW。`p2p_start` 只请求启动；用 `p2p_poll` 推进，`p2p_state` 只查询。每轮用 `p2p_next_event_v1` 读到 `P2P_AGAIN`；短缓冲返回事件头和所需大小，不出队。`p2p_stop` 在 NEW 返回 `P2P_STATE`，可取消启动，在停止中或停止后可重复调用。继续 poll 至 STOPPED，不可重启。`p2p_destroy` 可直接销毁任意存活状态的实例。

当前没有跨线程唤醒或外部 arena。生命周期、分配次数、队列容量及与架构附录的差异见[实现状态](docs/IMPLEMENTATION_STATUS.md)。
