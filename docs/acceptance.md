# 本地验收与 CI

`.github/workflows/acceptance.yml` 在 Ubuntu 上分别使用 GCC 和 Clang。每个编译器有 Tiny、Standard、Full、裁剪四个独立任务。前三项执行 `make verify`，包含 `check`、11 个 Clang 前端布局检查和构建/安装隔离检查。它们不代表 11 个平台的运行测试。每项上传 `work/` 下的文本报告；裁剪过程中的各次切换结果另见任务日志。

本机需要 GNU Make、POSIX shell、GNU binutils（包括支持 `--wrap` 的链接器）、允许 IPv4 回环的 Linux 环境和两个编译器。即使 `CC=gcc`，布局验证也需要 Clang。项目根目录运行：

```sh
set -e
export CLANG=${CLANG:-clang}  # 不在 PATH 时替换为绝对路径
for CC in gcc "$CLANG"; do
    export CC
    make clean
    for cell in tiny standard full trimmed; do
        sh tests/acceptance.sh "$cell"
    done
done
```

切换编译器或编译参数前须清理。裁剪任务先用 Full 关闭 servers/stun，再执行 `make clean`，确认 `work/build`、三个进程测试目录及 `work/process-bench` 均不存在。随后在同一目录不清理地连续 `make check`，检查依赖切换和恢复。Standard 和 Full 默认运行 `tests/rdv_loopback.c`，结果位于 `work/phase15-rdv/test.txt`。它使用内存夹具和本地 UDP，不依赖 path，也不是生产 RDV 服务或鉴权协议。

核对每个任务末尾的 `PASS acceptance:`，并保留各格日志。Standard/Full 的 `work/session-engine/test.txt` 和 `work/dual-loopback/test.txt` 均应 PASS；后者必须同时包含 `endpoint TX plans:`、`session RX:`、`two PAL UDP round trips`、`stable sid,` 四项 PASS。Tiny 默认两组均 SKIP。裁剪 buffer 或 pal/socket 时前者仍 PASS，后者 SKIP；裁剪 core、path 或等待依赖时两者均 SKIP。脚本还检查跳过时没有残留的对应测试二进制。

## 端点与进程测试断言

脚本查 `work/results/phase12/udp_endpoint.txt`、端点测试可执行文件及归档中的 `udp_endpoint.o`。端点按 08 + path + data 启用；关 codec 或 rdv 仍 PASS，关闭 data 时 14 和双路径测试仍 PASS，但端点和进程节点 SKIP。`peer_table.o` 只需 core、path、data，可用 `ar t work/build/libp2p-core.a` 单独核对。

脚本读取 `work/process-{frame,node,loopback}/test.txt`。frame 的成功行是 `process-frame: PASS`；node 和 loopback 必须分别匹配下述场景的完整 PASS 行，并将其打印到验收日志。PASS 时对应的 `work/build/test_process_*` 必须可执行，SKIP 时必须不存在；旧路径 `work/process-frame/test` 也不得残留。

| 配置 | frame | node、loopback |
| --- | --- | --- |
| Standard、Full；仅关 rdv 或 servers/stun | PASS | PASS |
| Tiny 默认；Tiny 只加 path、rdv；Standard 关 codec | SKIP | SKIP |
| Standard 单独关 data、path、buffer、core、pal/socket、timer、pal/clock、pal/poller 或 net | PASS | SKIP |
| Tiny 加 path、rdv、codec | PASS | PASS |

- `Process node:` 单 socket 上两个 Peer 双向收发，发送预算独立；检查容量、跨 Peer 拒收、压力下移除、槽位复用与恢复。
- `Process loopback:` 每端 16 次请求及回显，ID 不同，两子进程正常退出并回收。
- `Process migration:` 双端独立换路 A → B → A，会话稳定、双向回显；拒绝提前到达的 B、错误关联和过期 A。
- `Process faults:` 无响应、提前 EOF 和监督进程超时；核对退出状态、`ECHILD` 及文件描述符数量稳定。

## S4.4 双机验收前置条件（未测）

目前没有获授权的双机环境。[节点](../tests/process_node.c)固定绑定并校验 `127.0.0.1`，[监督程序](../tests/process_loopback.c)依赖本机 fork、管道和 waitpid。不能靠更换命令行地址跨机运行；CI、容器内回环和 B8 都不算双机证据。

1. 取得两台 Linux 主机和隔离网的明确授权，限定双方 IPv4 地址、UDP 端口、测试时间和允许的故障场景；核对双向路由、防火墙与 MTU，不对公网开放。
2. 两端记录提交、工具链、档位与参数，先通过本机 Standard。另备显式启用、可独立启动的测试入口，限定本地绑定和对端白名单；以带外配置替代管道，约定帧版本、关联、各轮代数与端口、请求数、超时及停止办法。保持默认测试只用回环。
3. 分别验证双向请求与回显、换路及旧代拒绝、授权范围内的错误来源、静默与断开。核对序号、内容、本地 sid/path 和收发拒绝计数；不得错投或重复交付，故障须有界退出。正常停止读到 STOPPED，核对资源释放和重启。双方保存场景、地址、时间、退出码与日志，逐项报告通过、失败或未测。

## 独立基准

`make bench`（UDP）、`make bench-packet-pool`、`make BUILD_PROFILE=standard bench-process`、`make BUILD_PROFILE=standard bench-window`、`make BUILD_PROFILE=standard bench-lookup` 和 `make BUILD_PROFILE=standard bench-layers` 均需单独执行，不参与 `check`、`verify` 或 CI 通过条件。`bench-window` 输出多 Peer 完成公平性及 RTT p50/p99；本轮三次测量见[补测记录](p1d_multi_peer_load.md)。`bench-lookup` 仅测 Peer 查找与计划补充/准入组合，不能代表 UDP 吞吐；见[数据面微基准](p1_data_benchmark.md)。UDP 和分层报告还需 Python 3。`make clean` 清理上述报告和二进制。
