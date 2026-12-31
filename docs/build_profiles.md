# 构建档位、裁剪与安装

[Makefile](../Makefile) 的 `BUILD_PROFILE` 选择源码目录，而非运行角色、资源上限或安全策略。只编译所选目录直接包含的 `*.c`。预留目录不会生成对象；Full 不会启动服务器。架构提出的独立角色选择还未实现。

| 档位 | 模块选择 | 默认测试差异 |
|---|---|---|
| `tiny`（默认） | core、buffer、data、pal/clock、pal/memory、pal/socket、pal/poller、net | 08 回环；13–15、session-engine、dual-loopback 跳过；分层基准到 B5 |
| `standard` | 在 Tiny 上增加 codec、candidate/stun、traversal、path、transport、protocol、security、pal/interface、pal/random、rdv、relay | 08、13、14、15、session-engine、dual-loopback；分层基准到 B6 |
| `full` | 在 Standard 上增加 servers/rdv、servers/relay、servers/stun、nal、ncm、nd | 当前与 Standard 相同，不表示服务可用 |

## 选择和安装

`ENABLE_<模块>=1` 强制加入，`=0` 排除，路径中的 `/` 改成 `_`。用 `make modules` 查看解析后的目录；它不列出单文件开关和测试依赖。切换编译器或编译参数前执行 `make clean`。以下命令从源码根目录执行：

```sh
make modules BUILD_PROFILE=full ENABLE_servers_stun=0
make check BUILD_PROFILE=tiny ENABLE_path=1 ENABLE_rdv=1
make check BUILD_PROFILE=standard ENABLE_path=0
make install BUILD_PROFILE=standard PREFIX=/usr DESTDIR="$PWD/work/tmp/stage"
```

`make` 始终编译 Packet 布局断言，不将该测试对象加入库。每次重建静态库都会先删除旧归档，避免残留已裁剪成员。`make install` 在有选中源码时安装 `lib/libp2p-core.a`；只有包含 core 才同时安装 `include/p2p.h`。不安装内部头；没有选中源码时不安装库。`PREFIX` 默认 `/usr/local`，建议使用空的 `DESTDIR` 检查结果，安装不会主动移除旧文件。

## 依赖与结果判读

`make check` 与 `make test` 等价。编号阶段查 `work/phase<阶段>/test.txt`，无编号测试查 `work/<名称>/test.txt`，按下表判断结果 应为 PASS 还是 SKIP。关闭依赖不会自动把模块加回。

| 阶段 | 必要条件 | 验证边界 |
|---|---|---|
| `07-poll` | core | `ENABLE_timer=1`（默认）且 net、pal/clock、pal/poller 均启用才有等待后端；缺失时验证 `P2P_UNSUPPORTED`，42/43 定时器测试跳过 |
| `08-loopback` | 等待后端 + core、buffer、pal/socket | 两个测试节点、本机 IPv4 UDP |
| `13-session` | path | [Session/Path 模型](../tests/session_model.c) 不依赖 Engine 或 PAL |
| `14-plan` | 08 的条件 + path | [本地发送准入](../tests/plan_loopback.c)，不含接收端会话绑定 |
| `session-engine` | core + path + 等待后端 | [S1 集成测试](../tests/session_engine.c) 不需要 buffer 或 UDP；库内 `path/session_engine.c` 只要求 core + path，不要求等待后端 |
| `dual-loopback` | 08 的条件 + path | [S2/S3 双路径夹具](../tests/dual_loopback.c)，无需 rdv，不归档入库 |
| `15-rdv` | 08 的条件 + rdv | [内存候选交换与 UDP 回显](../tests/rdv_loopback.c)，不依赖 path，rdv 开关不是服务实现 |

`make verify` 在 check 之外执行[前端检查](../tests/verify.sh)和[构建隔离测试](../tests/profiles.sh)。[完整验收](acceptance.md)中的 `trimmed` 是连续切换配置的脚本任务，不是第四种 `BUILD_PROFILE`。它会在同一目录反复更新结果，须保留日志才能回看每次切换。

## 可选基准

- `make bench-packet-pool` 需要 buffer，输出 `work/packet-pool-bench/report.txt`。[05b 索引模式](packet_pool_benchmark.md)由调用者选初始化函数，不由档位自动启用。
- `make bench` 需要 pal/socket；`ENABLE_udp_baseline`、`ENABLE_udp_metrics`、`ENABLE_udp_report` 默认均为 1，后一步依赖前一步。结果位于 `work/phase51-udp/` 至 `work/phase53-udp/` 的 `report.txt`。
- `make BUILD_PROFILE=standard bench-layers` 需要 08 的条件；path 决定是否追加 B6，不需要 rdv。见[测量口径](layer_benchmark.md)和 `work/phase09-layers/report.txt`。

UDP 报告和分层基准还需 Python 3。所有基准均独立于 check、verify 和验收矩阵。`make clean` 会清理生成的构建、临时文件和报告。资源、接口和计划限制详见[实现状态](IMPLEMENTATION_STATUS.md)。
