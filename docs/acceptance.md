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

切换编译器或编译参数前须清理。裁剪任务刻意在同一目录连续 `make check`，检查关闭 rdv、path、buffer、core、pal/socket、timer、pal/clock、pal/poller 或 net 时哪些测试必须跳过，最后在 Tiny 显式启用 path、rdv，验证恢复。Standard 和 Full 默认运行 `tests/rdv_loopback.c`，结果位于 `work/phase15-rdv/test.txt`。它使用内存夹具和本地 UDP，不依赖 path，也不是生产 RDV 服务或鉴权协议。

核对每个任务末尾的 `PASS acceptance:`，并保留各格日志。Standard/Full 的 `work/session-engine/test.txt` 和 `work/dual-loopback/test.txt` 均应 PASS；后者必须同时包含 `endpoint TX plans:`、`session RX:`、`two PAL UDP round trips`、`stable sid,` 四项 PASS。Tiny 默认两组均 SKIP。裁剪 buffer 或 pal/socket 时前者仍 PASS，后者 SKIP；裁剪 core、path 或等待依赖时两者均 SKIP。脚本还检查跳过时没有残留的对应测试二进制。

`make bench`（UDP）、`make bench-packet-pool` 和 `make BUILD_PROFILE=standard bench-layers` 均需单独执行，不参与 `check`、`verify` 或 CI 通过条件。UDP 和分层报告还需 Python 3。`make clean` 清理上述报告和二进制。
